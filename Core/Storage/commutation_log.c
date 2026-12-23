#include "commutation_log.h"
#include "w25q128.h"
#include "log_task.h"
#include <string.h>

#define CAPTURE_CAPACITY 60000U
#define LOG_FIRST_ADDRESS 0x00800000U
#define LOG_SLOT_SIZE 0x00020000U
#define LOG_SLOT_COUNT 32U
#define LOG_SECTOR_SIZE 4096U
#define LOG_PAGE_SIZE 256U
#define LOG_MAGIC 0x31474C43U /* CLG1, little endian */
#define LOG_FORMAT 1U

/* Dedicated D2 SRAM1 region, clear of ADC and W5500 DMA buffers. */
static uint16_t angles[CAPTURE_CAPACITY] __attribute__((at(0x30001000), aligned(32)));

typedef struct {
  uint32_t magic;
  uint32_t format;
  uint32_t count;
  uint32_t invalidCount;
  uint32_t overflow;
  uint32_t polePairs;
} CommutationLogHeader;

enum { RECORDING, READY, ERASING, WRITING, COMMITTING, DONE, FAILED };
static volatile uint32_t state;
static uint32_t count, invalidCount, overflow;
static uint32_t slotAddress, eraseOffset, writeOffset;
volatile uint16_t g_commutationAngleRaw = UINT16_MAX;

void CommutationLog_Record(uint16_t angle)
{
  g_commutationAngleRaw = angle;
  if (count >= CAPTURE_CAPACITY) {
    overflow = 1U;
    return;
  }
  angles[count++] = angle;
  if (angle == UINT16_MAX) ++invalidCount;
}

void CommutationLog_Finish(void)
{
  __DMB();
  state = READY;
}

static void Fail(void)
{
  state = FAILED;
  Log_Write("Commutation angle capture: Flash write failed or all slots occupied");
}

static int ProgramVerified(uint32_t address, const uint8_t *data, uint16_t size)
{
  uint8_t readback[LOG_PAGE_SIZE];
  return W25Q128_ProgramPage(address, data, size) == HAL_OK &&
         W25Q128_Read(address, readback, size) == HAL_OK &&
         memcmp(readback, data, size) == 0;
}

void CommutationLog_Poll(void)
{
  const uint32_t dataSize = count * sizeof(angles[0]);
  if (state == READY) {
    uint32_t magic;
    /* Retain previous captures. Reuse only a slot without a committed header. */
    for (uint32_t slot = 0U; slot < LOG_SLOT_COUNT; ++slot) {
      const uint32_t address = LOG_FIRST_ADDRESS + slot * LOG_SLOT_SIZE;
      if (W25Q128_Read(address, (uint8_t *)&magic, sizeof(magic)) != HAL_OK) {
        Fail();
        return;
      }
      if (magic == UINT32_MAX) {
        slotAddress = address;
        state = ERASING;
        return;
      }
    }
    Fail();
  } else if (state == ERASING) {
    if (W25Q128_EraseSector(slotAddress + eraseOffset) != HAL_OK) {
      Fail();
      return;
    }
    eraseOffset += LOG_SECTOR_SIZE;
    if (eraseOffset >= LOG_SECTOR_SIZE + dataSize) state = WRITING;
  } else if (state == WRITING) {
    if (writeOffset == dataSize) {
      state = COMMITTING;
      return;
    }
    const uint32_t remaining = dataSize - writeOffset;
    const uint16_t size = (uint16_t)(remaining < LOG_PAGE_SIZE ? remaining : LOG_PAGE_SIZE);
    if (!ProgramVerified(slotAddress + LOG_SECTOR_SIZE + writeOffset,
                         (const uint8_t *)angles + writeOffset, size)) {
      Fail();
      return;
    }
    writeOffset += size;
  } else if (state == COMMITTING) {
    const CommutationLogHeader header = {
      LOG_MAGIC, LOG_FORMAT, count, invalidCount, overflow, 21U
    };
    /* Commit only after all angle pages have been written and verified. */
    if (!ProgramVerified(slotAddress, (const uint8_t *)&header, sizeof(header))) {
      Fail();
      return;
    }
    state = DONE;
    Log_Printf("Commutation capture saved: addr=0x%08lx count=%lu invalid=%lu overflow=%lu",
               (unsigned long)slotAddress, (unsigned long)count,
               (unsigned long)invalidCount, (unsigned long)overflow);
  }
}
