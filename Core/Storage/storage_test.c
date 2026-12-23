#include "storage_test.h"
#include "bl24c256.h"
#include "log_task.h"
#include "w25q128.h"
#include <string.h>

/* 取 Flash 最后一个扇区和 EEPROM 最后一页的起始地址。
 * 两边各使用 16 字节，写入范围都落在各自的单页内。 */
#define FLASH_TEST_ADDRESS  0xFFF000U
#define EEPROM_TEST_ADDRESS 0x7FC0U

/* 交替位、全零、全一及其他字节用于检查不同的位组合。 */
static const uint8_t pattern[] = {
  0x53, 0x54, 0x4D, 0x33, 0x32, 0x48, 0x37, 0x35,
  0xAE, 0x51, 0x5A, 0xA5, 0x00, 0xFF, 0x81, 0x7E
};

static void Verify(const char *name, uint32_t address,
                   HAL_StatusTypeDef (*read)(uint32_t, uint8_t *, uint16_t),
                   HAL_StatusTypeDef (*write)(uint32_t, const uint8_t *, uint16_t))
{
  uint8_t data[sizeof(pattern)];
  HAL_StatusTypeDef result = read(address, data, sizeof(data));
  unsigned i;

  if (result != HAL_OK) {
    Log_Printf("STORAGE %s FAIL initial read HAL=%u", name, (unsigned)result);
    return;
  }
  /* 复位后读到匹配的测试数据即可通过，避免每次启动重复写入。 */
  if (memcmp(data, pattern, sizeof(data)) == 0) {
    Log_Printf("STORAGE %s PASS existing pattern at 0x%06lX (%u bytes)",
               name, (unsigned long)address, (unsigned)sizeof(data));
    return;
  }
  /* 只对全 0xFF 的测试范围执行写入，遇到已有数据即跳过。 */
  for (i = 0; i < sizeof(data); ++i) {
    if (data[i] != 0xFFU) {
      Log_Printf("STORAGE %s SKIP address 0x%06lX contains 0x%02X",
                 name, (unsigned long)(address + i), (unsigned)data[i]);
      return;
    }
  }

  result = write(address, pattern, sizeof(pattern));
  if (result != HAL_OK) {
    Log_Printf("STORAGE %s FAIL write HAL=%u", name, (unsigned)result);
    return;
  }
  /* 驱动等待内部写周期结束后，重新发起总线读操作。
   * 逐字节对比并报告首个失配地址、期望值和实读值。 */
  result = read(address, data, sizeof(data));
  if (result != HAL_OK) {
    Log_Printf("STORAGE %s FAIL readback HAL=%u", name, (unsigned)result);
    return;
  }
  for (i = 0; i < sizeof(data); ++i) {
    if (data[i] != pattern[i]) {
      Log_Printf("STORAGE %s FAIL verify at 0x%06lX expected=%02X actual=%02X",
                 name, (unsigned long)(address + i), (unsigned)pattern[i], (unsigned)data[i]);
      return;
    }
  }
  Log_Printf("STORAGE %s PASS write/readback at 0x%06lX (%u bytes)",
             name, (unsigned long)address, (unsigned)sizeof(data));
}

void StorageTest_Run(void)
{
  uint8_t id[3];
  /* 先确认 SPI 芯片的 JEDEC ID。Flash 和 EEPROM 分开检测，
   * 即使第一颗芯片失败，也继续检查第二颗。 */
  HAL_StatusTypeDef result = W25Q128_ReadJedecId(id);
  if (result != HAL_OK) {
    Log_Printf("STORAGE W25Q128JV FAIL JEDEC read HAL=%u", (unsigned)result);
  } else if (id[0] != 0xEFU || id[1] != 0x40U || id[2] != 0x18U) {
    Log_Printf("STORAGE W25Q128JV FAIL JEDEC ID=%02X %02X %02X (expected EF 40 18)",
               (unsigned)id[0], (unsigned)id[1], (unsigned)id[2]);
  } else {
    result = W25Q128_WaitReady(450U);
    if (result == HAL_OK) {
      Verify("W25Q128JV", FLASH_TEST_ADDRESS, W25Q128_Read, W25Q128_ProgramPage);
    } else {
      Log_Printf("STORAGE W25Q128JV FAIL wait ready HAL=%u", (unsigned)result);
    }
  }

  result = BL24C256_WaitReady();
  if (result == HAL_OK) {
    Verify("BL24C256A", EEPROM_TEST_ADDRESS, BL24C256_Read, BL24C256_WritePage);
  } else {
    Log_Printf("STORAGE BL24C256A FAIL no ACK at I2C 0x50 HAL=%u", (unsigned)result);
  }
}
