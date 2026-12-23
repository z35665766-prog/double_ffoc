#if defined(OTA_APP)
#include "ota_task.h"
#include "ota_sha256.h"
#include "boot_layout.h"
#include "adc.h"
#include "main.h"
#include "net_task.h"
#include "net_protocol.h"
#include "w25q128.h"
#include <string.h>

enum { OTA_INFO=0x10, OTA_BEGIN, OTA_DATA, OTA_FINISH, OTA_REBOOT,
       OTA_FLAGS, OTA_LIST, OTA_SELECT, OTA_ABORT };
enum { OK, BAD_REQUEST, BUSY, STORAGE_ERROR, BAD_IMAGE, NO_SLOT, BAD_OFFSET, VERSION_CONFLICT };
enum { CHUNK = 128, HEALTH_MS = 5000, REBOOT_DELAY_MS = 300 };
#define SCRATCH_SLOT BOOT_SLOT_COUNT
#define SCRATCH_MAGIC 0x31484353U

typedef struct {
  uint32_t magic, target;
  BootManifest manifest;
  uint32_t checksum;
} ScratchRecord;

static const char model[BOOT_LABEL_SIZE] = "STM32H750VBT6";
static BootSelection selection;
static struct {
  BootManifest manifest;
  uint32_t offset;
  uint8_t slot, finished, victim;
} download;
static uint32_t rebootAt, healthySince, trialStarted, lastScan, lastScanAt, adcFaultCount;
static uint8_t rebootPending, ready, watchdogRequired, sessionBound, adcHealthy, recoveryPending;
static uint32_t nextRecovery;
static unsigned RecoverScratch(void);

static uint32_t Get32(const uint8_t *p)
{
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | p[3];
}

static void Put32(uint8_t *p, uint32_t value)
{
  for (unsigned i = 0; i < 4U; ++i) p[i] = (uint8_t)(value >> (24U - i * 8U));
}

static unsigned RunningSlot(void)
{
  return selection.phase == BOOT_TRIAL ? selection.candidate : selection.active;
}

static int Save(BootSelection *next)
{
  if (!Boot_WriteSelection(next)) return 0;
  selection = *next;
  return 1;
}

static int ReadScratch(ScratchRecord *record)
{
  if (W25Q128_Read(Boot_SlotHeader(SCRATCH_SLOT), (uint8_t *)record, sizeof(*record)) != HAL_OK)
    return -1;
  return record->magic == SCRATCH_MAGIC && record->target < BOOT_SLOT_COUNT &&
         Boot_ValidImageHeader(&record->manifest.image) &&
         record->checksum == ~Boot_Crc32Update(UINT32_MAX, record, offsetof(ScratchRecord, checksum));
}

void Ota_Init(void)
{
  BootManifest running;
  ScratchRecord scratch;
  download.slot = BOOT_NONE;
  ready = Boot_ReadSelection(&selection) &&
          Boot_ReadManifest(RunningSlot(), &running) == 2;
  /* The loader starts IWDG only for OTA manifests. */
  watchdogRequired = ready;
  if (!ready) return;
  healthySince = lastScanAt = trialStarted = HAL_GetTick();
  lastScan = g_adcStats.completedScans;
  adcFaultCount = g_adcStats.timeouts;
  recoveryPending = ReadScratch(&scratch) != 0;
  nextRecovery = healthySince;
}

static int CheckAdc(uint32_t now)
{
  uint32_t scans = g_adcStats.completedScans;
  if (scans != lastScan) {
    lastScan = scans;
    lastScanAt = now;
  }
  if (g_adcStats.timeouts != adcFaultCount) {
    adcFaultCount = g_adcStats.timeouts;
    healthySince = now;
  }
  adcHealthy = g_adcStats.currentZeroReady && now - lastScanAt <= 500U &&
               !g_adcStats.lastAdcError && !g_adcStats.lastDmaError;
  return adcHealthy;
}

void Ota_Poll(uint32_t now)
{
  if (!ready) return;
  if (rebootPending && (int32_t)(now - rebootAt) >= 0) NVIC_SystemReset();
  if (!CheckAdc(now) || (selection.phase == BOOT_TRIAL && !g_netStats.chipReady)) {
    healthySince = now;
    return;
  }
  if (selection.phase == BOOT_TRIAL && now - trialStarted >= 15000U) return;
  if (watchdogRequired) IWDG1->KR = 0xAAAAU;
  if (recoveryPending && selection.phase != BOOT_TRIAL &&
      (int32_t)(now - nextRecovery) >= 0) {
    unsigned result = RecoverScratch();
    nextRecovery = HAL_GetTick() + 2000U;
    if (result == OK) recoveryPending = 0;
  }
  if (selection.phase == BOOT_TRIAL && now - healthySince >= HEALTH_MS) {
    BootSelection next = selection;
    next.previous = next.active;
    next.active = next.candidate;
    next.candidate = BOOT_NONE;
    next.phase = BOOT_STABLE;
    next.reason = BOOT_REASON_NONE;
    next.failedMask &= ~(1UL << next.active);
    if (!Save(&next)) NVIC_SystemReset();
  }
}

static unsigned Verify(unsigned slot, BootManifest *manifest, int compareCrc)
{
  OtaSha256 sha;
  uint8_t block[256], digest[32];
  uint32_t crc = UINT32_MAX, vectors[2];
  OtaSha256_Init(&sha);
  for (uint32_t offset = 0; offset < manifest->image.length; offset += sizeof(block)) {
    uint32_t length = manifest->image.length - offset;
    if (length > sizeof(block)) length = sizeof(block);
    if (W25Q128_Read(Boot_SlotData(slot) + offset, block, (uint16_t)length) != HAL_OK)
      return STORAGE_ERROR;
    if (!offset) memcpy(vectors, block, sizeof(vectors));
    OtaSha256_Update(&sha, block, length);
    crc = Boot_Crc32Update(crc, block, length);
  }
  OtaSha256_Final(&sha, digest);
  if (memcmp(digest, manifest->digest, sizeof(digest)) || !Boot_ValidVectors(vectors, manifest->image.length) ||
      (compareCrc && ~crc != manifest->image.crc32)) return BAD_IMAGE;
  manifest->image.crc32 = ~crc;
  return OK;
}

static unsigned DecimalPair(const uint8_t *text)
{
  return (text[0] - '0') * 10U + (text[1] - '0');
}

/* Fixed width, so chronological order is also lexicographic order. */
static int ValidVersion(const uint8_t *label)
{
  static const char pattern[] = "dddd-dd-dd dd:dd";
  static const uint8_t days[] = {31,28,31,30,31,30,31,31,30,31,30,31};
  for (unsigned i = 0; i < sizeof(pattern) - 1U; ++i) {
    if (pattern[i] == 'd') {
      if (label[i] < '0' || label[i] > '9') return 0;
    } else if (label[i] != pattern[i]) return 0;
  }
  for (unsigned i = sizeof(pattern) - 1U; i < BOOT_LABEL_SIZE; ++i) if (label[i]) return 0;
  unsigned year = DecimalPair(label) * 100U + DecimalPair(label + 2);
  unsigned month = DecimalPair(label + 5);
  unsigned day = DecimalPair(label + 8);
  if (!year || !month || month > 12U || !day || DecimalPair(label + 11) > 23U ||
      DecimalPair(label + 14) > 59U) return 0;
  unsigned leap = month == 2U && year % 4U == 0U && (year % 100U != 0U || year % 400U == 0U);
  if (day > days[month - 1U] + leap) return 0;
  return 1;
}

static int ProtectedSlot(unsigned slot)
{
  return slot == selection.active || slot == selection.previous || slot == selection.candidate;
}

static unsigned RecoverScratch(void)
{
  ScratchRecord record;
  BootManifest target;
  int present = ReadScratch(&record);
  if (present <= 0) return present == 0 ? OK : STORAGE_ERROR;

  unsigned slot = record.target;
  int copied = Boot_ReadManifest(slot, &target) == 2 &&
               !memcmp(record.manifest.digest, target.digest, sizeof(target.digest)) &&
               !memcmp(record.manifest.version, target.version, sizeof(target.version)) &&
               target.image.length == record.manifest.image.length &&
               Verify(slot, &target, 1) == OK;
  if (!copied) {
    if (ProtectedSlot(slot)) return BUSY;
    unsigned checked = Verify(SCRATCH_SLOT, &record.manifest, 1);
    if (checked != OK) return checked;
    if (W25Q128_EraseSector(Boot_SlotHeader(slot)) != HAL_OK) return STORAGE_ERROR;
    uint8_t block[256];
    for (uint32_t offset = 0; offset < record.manifest.image.length; offset += sizeof(block)) {
      if ((offset % BOOT_SECTOR_SIZE) == 0U) {
        if (!CheckAdc(HAL_GetTick())) return BUSY;
        if (watchdogRequired) IWDG1->KR = 0xAAAAU;
        if (W25Q128_EraseSector(Boot_SlotData(slot) + offset) != HAL_OK) return STORAGE_ERROR;
      }
      uint32_t length = record.manifest.image.length - offset;
      if (length > sizeof(block)) length = sizeof(block);
      if (W25Q128_Read(Boot_SlotData(SCRATCH_SLOT) + offset, block, (uint16_t)length) != HAL_OK ||
          W25Q128_ProgramPage(Boot_SlotData(slot) + offset, block, (uint16_t)length) != HAL_OK)
        return STORAGE_ERROR;
    }
    checked = Verify(slot, &record.manifest, 1);
    if (checked != OK) return checked;
    if (!Boot_WriteManifest(slot, &record.manifest)) return STORAGE_ERROR;
  }

  if (selection.phase != BOOT_STAGED || selection.candidate != slot) {
    BootSelection next = selection;
    next.candidate = (uint8_t)slot;
    next.phase = BOOT_STAGED;
    next.failedMask &= ~(1UL << slot);
    if (!Save(&next)) return STORAGE_ERROR;
  }
  if (download.slot == SCRATCH_SLOT) {
    download.slot = (uint8_t)slot;
    download.manifest = record.manifest;
    download.finished = 1;
  }
  return W25Q128_EraseSector(Boot_SlotHeader(SCRATCH_SLOT)) == HAL_OK ? OK : STORAGE_ERROR;
}

static unsigned Begin(const uint8_t *body, uint16_t size)
{
  if (size != 100U || memcmp(body, model, sizeof(model)) || !ValidVersion(body + 32))
    return BAD_REQUEST;
  if (recoveryPending) return BUSY;
  uint32_t length = Get32(body + 64);
  if (length < 8U || length > BOOT_APP_CODE_MAX) return BAD_IMAGE;
  if (download.slot != BOOT_NONE) {
    return length == download.manifest.image.length &&
           !memcmp(body + 32, download.manifest.version, 32) &&
           !memcmp(body + 68, download.manifest.digest, 32) ? OK : BUSY;
  }
  if (selection.phase == BOOT_TRIAL || rebootPending) return BUSY;

  unsigned vacant = BOOT_NONE, oldest = BOOT_NONE;
  char oldestVersion[BOOT_LABEL_SIZE] = {0};
  BootManifest manifest;
  for (unsigned slot = 0; slot < BOOT_SLOT_COUNT; ++slot) {
    int format = Boot_ReadManifest(slot, &manifest);
    if (format == 2 && !memcmp(body + 32, manifest.version, 32)) {
      if (manifest.image.length != length || memcmp(body + 68, manifest.digest, 32))
        return VERSION_CONFLICT;
      download.manifest = manifest;
      download.slot = slot;
      download.offset = length;
      download.finished = 1;
      return OK;
    }
    if (!ProtectedSlot(slot) && format == 2) {
      /* Pre-date versions sort before dated builds, retaining their original slot order. */
      const char *version = ValidVersion((const uint8_t *)manifest.version) ? manifest.version : "";
      if (oldest == BOOT_NONE || strcmp(version, oldestVersion) < 0) {
        oldest = slot;
        strcpy(oldestVersion, version);
      }
    }
    if (!ProtectedSlot(slot) && !format && vacant == BOOT_NONE) {
      uint8_t blank[sizeof(BootManifest)];
      if (W25Q128_Read(Boot_SlotHeader(slot), blank, sizeof(blank)) != HAL_OK) return STORAGE_ERROR;
      unsigned i = 0;
      while (i < sizeof(blank) && blank[i] == 0xFFU) ++i;
      if (i == sizeof(blank)) vacant = slot;
    }
  }
  if (vacant == BOOT_NONE && oldest == BOOT_NONE) return NO_SLOT;
  if (vacant == BOOT_NONE && W25Q128_EraseSector(Boot_SlotHeader(SCRATCH_SLOT)) != HAL_OK)
    return STORAGE_ERROR;

  memset(&download.manifest, 0, sizeof(download.manifest));
  download.manifest.image.magic = BOOT_IMAGE_MAGIC;
  download.manifest.image.loadAddress = BOOT_APP_BASE;
  download.manifest.image.length = length;
  memcpy(download.manifest.version, body + 32, 32);
  memcpy(download.manifest.digest, body + 68, 32);
  download.slot = (uint8_t)(vacant == BOOT_NONE ? SCRATCH_SLOT : vacant);
  download.victim = (uint8_t)oldest;
  download.offset = download.finished = 0;
  return OK;
}

static unsigned Data(const uint8_t *body, uint16_t size)
{
  if (download.slot == BOOT_NONE || download.finished || size <= 4U || size > CHUNK + 4U)
    return BAD_REQUEST;
  uint32_t offset = Get32(body), length = size - 4U;
  uint32_t remaining = download.manifest.image.length - download.offset;
  if (offset != download.offset || length != (remaining < CHUNK ? remaining : CHUNK))
    return BAD_OFFSET;
  uint32_t address = Boot_SlotData(download.slot) + offset;
  uint8_t check[CHUNK];
  if ((offset % BOOT_SECTOR_SIZE == 0U && W25Q128_EraseSector(address) != HAL_OK) ||
      W25Q128_Read(address, check, (uint16_t)length) != HAL_OK) return STORAGE_ERROR;
  if (memcmp(check, body + 4, length)) {
    for (unsigned i = 0; i < length; ++i) if (check[i] != 0xFFU) return STORAGE_ERROR;
    if (W25Q128_ProgramPage(address, body + 4, (uint16_t)length) != HAL_OK ||
        W25Q128_Read(address, check, (uint16_t)length) != HAL_OK ||
        memcmp(check, body + 4, length)) return STORAGE_ERROR;
  }
  download.offset += length;
  return OK;
}

static unsigned Finish(const uint8_t *body, uint16_t size)
{
  if (download.slot == BOOT_NONE || size != 32U || download.offset != download.manifest.image.length ||
      memcmp(body, download.manifest.digest, 32)) return BAD_REQUEST;
  unsigned result = Verify(download.slot, &download.manifest, download.finished);
  if (result != OK) return result;
  if (download.slot == SCRATCH_SLOT) {
    ScratchRecord record;
    record.magic = SCRATCH_MAGIC;
    record.target = download.victim;
    record.manifest = download.manifest;
    record.checksum = ~Boot_Crc32Update(UINT32_MAX, &record, offsetof(ScratchRecord, checksum));
    if (W25Q128_ProgramPage(Boot_SlotHeader(SCRATCH_SLOT), (const uint8_t *)&record, sizeof(record)) != HAL_OK)
      return STORAGE_ERROR;
    recoveryPending = 1;
    result = RecoverScratch();
    recoveryPending = result != OK;
    return result;
  }
  if (!download.finished) {
    if (!Boot_WriteManifest(download.slot, &download.manifest)) return STORAGE_ERROR;
    download.finished = 1;
  }
  BootSelection next = selection;
  next.candidate = download.slot;
  next.phase = BOOT_STAGED;
  return Save(&next) ? OK : STORAGE_ERROR;
}

static unsigned Activate(unsigned slot)
{
  if (selection.phase == BOOT_TRIAL || rebootPending) return BUSY;
  BootManifest manifest;
  if (slot == selection.active || Boot_ReadManifest(slot, &manifest) != 2) return BAD_REQUEST;
  unsigned result = Verify(slot, &manifest, 1);
  if (result != OK) return result;
  BootSelection next = selection;
  next.candidate = slot;
  next.phase = BOOT_ARMED;
  if (!Save(&next)) return STORAGE_ERROR;
  rebootAt = HAL_GetTick() + REBOOT_DELAY_MS;
  rebootPending = 1;
  return OK;
}

static uint16_t BuildInfo(uint8_t *out)
{
  BootManifest running;
  memcpy(out, model, 32);
  if (Boot_ReadManifest(RunningSlot(), &running)) {
    memcpy(out + 32, running.version, 32);
    memcpy(out + 65, running.digest, 32);
  }
  out[64] = selection.phase == BOOT_ROLLBACK ? 3 : selection.phase == BOOT_STABLE ? 2 : 1;
  return 97;
}

static uint16_t BuildFlags(uint8_t *out)
{
  out[0] = selection.phase;
  out[1] = (uint8_t)RunningSlot();
  out[2] = selection.previous;
  out[3] = selection.candidate;
  out[4] = (uint8_t)selection.reason;
  out[5] = (watchdogRequired ? 1U : 0U) |
           (download.slot != BOOT_NONE ? 4U : 0U) | (download.finished ? 8U : 0U) |
           (rebootPending ? 16U : 0U) | (adcHealthy ? 32U : 0U) | (g_netStats.chipReady ? 64U : 0U) |
           (recoveryPending ? 128U : 0U);
  Put32(out + 6, selection.resetFlags);
  Put32(out + 10, download.offset);
  Put32(out + 14, download.slot == BOOT_NONE ? 0 : download.manifest.image.length);
  return 18;
}

static uint16_t BuildSlot(unsigned slot, uint8_t *out)
{
  BootManifest manifest;
  int format = Boot_ReadManifest(slot, &manifest);
  out[0] = (uint8_t)slot;
  out[1] = (format ? 1U : 0U) | (slot == RunningSlot() ? 2U : 0U) |
           (slot == selection.previous ? 4U : 0U) | (slot == selection.candidate ? 8U : 0U) |
           ((selection.failedMask & (1UL << slot)) ? 16U : 0U) | (format == 1 ? 32U : 0U);
  if (format) {
    Put32(out + 2, manifest.image.length);
    memcpy(out + 6, manifest.version, 32);
    memcpy(out + 38, manifest.digest, 32);
  }
  return 70;
}

uint16_t Ota_TcpReply(const uint8_t *frame, uint8_t *out)
{
  uint8_t reply[98] = {0};
  const uint8_t *body = frame + NET_HEADER_SIZE;
  uint16_t size = ((uint16_t)frame[6] << 8) | frame[7], length = 0;
  uint16_t sequence = ((uint16_t)frame[4] << 8) | frame[5];
  unsigned status = BAD_REQUEST;
  if (!ready) {
    status = STORAGE_ERROR;
  } else {
    switch (frame[3]) {
      case OTA_INFO:
        if (!size) { length = BuildInfo(reply + 1); status = OK; }
        break;
      case OTA_FLAGS:
        if (!size) { length = BuildFlags(reply + 1); status = OK; }
        break;
      case OTA_LIST:
        if (size == 1U && body[0] < BOOT_SLOT_COUNT) { length = BuildSlot(body[0], reply + 1); status = OK; }
        break;
      case OTA_BEGIN:
      case OTA_DATA:
        if (frame[3] == OTA_BEGIN) {
          status = Begin(body, size);
          sessionBound = status == OK;
        } else if (sessionBound) {
          status = Data(body, size);
        }
        if (status == OK) { Put32(reply + 1, download.offset); length = 4; }
        break;
      case OTA_FINISH:
        if (sessionBound) status = Finish(body, size);
        break;
      case OTA_REBOOT:
        if (sessionBound && !recoveryPending && size == 32U &&
            selection.phase == BOOT_STAGED && download.finished &&
            !memcmp(body, download.manifest.digest, 32)) status = Activate(selection.candidate);
        break;
      case OTA_SELECT:
        if (size == 1U && body[0] < BOOT_SLOT_COUNT && download.slot == BOOT_NONE && !recoveryPending)
          status = Activate(body[0]);
        break;
      case OTA_ABORT:
        if (!size && !rebootPending && !recoveryPending && selection.phase != BOOT_TRIAL) {
          BootSelection next = selection;
          status = OK;
          if (selection.phase == BOOT_STAGED) {
            next.phase = BOOT_STABLE;
            next.candidate = BOOT_NONE;
            if (!Save(&next)) status = STORAGE_ERROR;
          }
          if (status == OK) {
            download.slot = BOOT_NONE;
            download.offset = download.finished = 0;
            sessionBound = 0;
          }
        }
        break;
      default:
        return NetProtocol_Reply(frame, out);
    }
  }
  reply[0] = (uint8_t)status;
  return NetProtocol_Pack(out, frame[3] | 0x80U, sequence, reply, length + 1U);
}

void Ota_ResetSession(void)
{
  sessionBound = 0;
}
#endif
