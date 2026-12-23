#include "boot_layout.h"
#include "w25q128.h"
#include <stddef.h>
#include <string.h>

uint32_t Boot_SlotHeader(unsigned slot)
{
  return slot == BOOT_FACTORY ? BOOT_LEGACY_HEADER : BOOT_SLOT_HEADER + slot * BOOT_SLOT_STRIDE;
}

uint32_t Boot_SlotData(unsigned slot)
{
  return slot == BOOT_FACTORY ? BOOT_LEGACY_DATA : BOOT_SLOT_DATA + slot * BOOT_SLOT_STRIDE;
}

uint32_t Boot_Crc32Update(uint32_t crc, const void *data, uint32_t length)
{
  const uint8_t *bytes = data;
  for (uint32_t i = 0; i < length; ++i) {
    crc ^= bytes[i];
    for (unsigned bit = 0; bit < 8; ++bit)
      crc = (crc >> 1) ^ ((crc & 1U) ? 0xEDB88320U : 0U);
  }
  return crc;
}

int Boot_ValidImageHeader(const BootImageHeader *header)
{
  return header->magic == BOOT_IMAGE_MAGIC && header->loadAddress == BOOT_APP_BASE &&
         header->length >= 8U && header->length <= BOOT_APP_CODE_MAX;
}

int Boot_ValidVectors(const uint32_t vectors[2], uint32_t length)
{
  uint32_t entry = vectors[1] & ~1U;
  return (vectors[0] & 7U) == 0U && vectors[0] > BOOT_APP_STACK_MIN &&
         vectors[0] <= BOOT_APP_STACK_MAX && (vectors[1] & 1U) &&
         entry >= BOOT_APP_BASE && entry < BOOT_APP_BASE + length;
}

/* 返回 2 表示含版本和摘要的新镜像，1 表示迁移前的出厂镜像。 */
int Boot_ReadManifest(unsigned slot, BootManifest *manifest)
{
  if ((slot >= BOOT_SLOT_COUNT && slot != BOOT_FACTORY) ||
      W25Q128_Read(Boot_SlotHeader(slot), (uint8_t *)manifest, sizeof(*manifest)) != HAL_OK ||
      !Boot_ValidImageHeader(&manifest->image)) return 0;
  if (manifest->format == BOOT_MANIFEST_V2 && manifest->version[0] &&
      manifest->version[BOOT_LABEL_SIZE - 1U] == 0 &&
      manifest->checksum == ~Boot_Crc32Update(UINT32_MAX, manifest, offsetof(BootManifest, checksum)))
    return 2;
  if (slot == BOOT_FACTORY && manifest->format == UINT32_MAX) {
    memset(manifest->version, 0, sizeof(manifest->version));
    memcpy(manifest->version, "factory", sizeof("factory"));
    memset(manifest->digest, 0, sizeof(manifest->digest));
    return 1;
  }
  return 0;
}

int Boot_WriteManifest(unsigned slot, BootManifest *manifest)
{
  BootManifest readback;
  if (slot >= BOOT_SLOT_COUNT) return 0;
  manifest->format = BOOT_MANIFEST_V2;
  manifest->checksum = ~Boot_Crc32Update(UINT32_MAX, manifest, offsetof(BootManifest, checksum));
  return W25Q128_ProgramPage(Boot_SlotHeader(slot), (const uint8_t *)manifest, sizeof(*manifest)) == HAL_OK &&
         Boot_ReadManifest(slot, &readback) == 2 && memcmp(&readback, manifest, sizeof(readback)) == 0;
}

static int ReadRecord(uint32_t address, BootSelection *record)
{
  if (W25Q128_Read(address, (uint8_t *)record, sizeof(*record)) != HAL_OK) return -1;
  return record->magic == BOOT_META_MAGIC &&
         (record->active < BOOT_SLOT_COUNT || record->active == BOOT_FACTORY) &&
         (record->previous < BOOT_SLOT_COUNT || record->previous == BOOT_NONE || record->previous == BOOT_FACTORY) &&
         (record->candidate < BOOT_SLOT_COUNT || record->candidate == BOOT_NONE) &&
         record->phase <= BOOT_ROLLBACK &&
         record->checksum == ~Boot_Crc32Update(UINT32_MAX, record, offsetof(BootSelection, checksum));
}

static int ReadNewest(BootSelection *selection)
{
  BootSelection other;
  int first = ReadRecord(BOOT_META_FIRST, selection);
  int second = ReadRecord(BOOT_META_SECOND, &other);
  if (second == 1 && (first != 1 || (int32_t)(other.generation - selection->generation) > 0)) {
    *selection = other;
    return 2;
  }
  if (first == 1) return 1;
  memset(selection, 0, sizeof(*selection));
  selection->active = BOOT_FACTORY;
  selection->previous = selection->candidate = BOOT_NONE;
  return (first < 0 || second < 0) ? -1 : 0;
}

int Boot_ReadSelection(BootSelection *selection)
{
  return ReadNewest(selection) >= 0;
}

int Boot_WriteSelection(BootSelection *selection)
{
  BootSelection latest, check;
  int newest = ReadNewest(&latest);
  if (newest < 0) return 0;
  /* Erase only the older copy. A torn update leaves the previous record readable. */
  uint32_t address = newest == 1 ? BOOT_META_SECOND : BOOT_META_FIRST;
  selection->magic = BOOT_META_MAGIC;
  selection->generation = latest.generation + 1U;
  selection->checksum = ~Boot_Crc32Update(UINT32_MAX, selection, offsetof(BootSelection, checksum));
  return W25Q128_EraseSector(address) == HAL_OK &&
         W25Q128_ProgramPage(address, (const uint8_t *)selection, sizeof(*selection)) == HAL_OK &&
         ReadRecord(address, &check) == 1 && memcmp(&check, selection, sizeof(check)) == 0;
}
