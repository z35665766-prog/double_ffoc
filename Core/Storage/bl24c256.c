/*
 * BL24C256A-PARC I²C EEPROM 工作原理
 *
 * 一、存储阵列与字节改写
 * 芯片用存储单元的电荷状态保存数据，断电后仍能保留。容量为 256 Kbit
 *（32 KiB），字节地址范围为 0x0000～0x7FFF。传输内部地址时使用
 * 两个字节，高字节在前。主机可以指定要改写的字节，芯片在内部写入周期
 * 完成所需的擦写。页大小为 64 字节，页边界限制的是单次写入的数据范围。
 *
 * 二、板上接线与 I²C 器件地址
 * PB6 为 I2C1_SCL，PB7 为 I2C1_SDA。两线为开漏信号，由板上电阻上拉，
 * 空闲时为高。SDA 在 SCL 为高时从高变低表示 START，从低变高表示 STOP。
 * 每传完 8 位，接收方在第 9 个时钟把 SDA 拉低表示 ACK，释放 SDA
 * 表示 NACK。A2、A1、A0 在板上均接地，器件地址为二进制 1010000，
 * 即 7 位地址 0x50。总线上的地址字节为 0xA0（写）或 0xA1（读）。
 * STM32 HAL 接收左移一位的 0xA0 参数，并按所选操作设置最低位。
 * WP 位于 PD5 网络，低电平允许写入，高电平保护存储阵列，读取仍可用。
 *
 * 三、按地址读取
 * 先发「START → 0xA0 → 内部地址高字节 → 低字节」来设置地址指针，
 * 再发「重复 START → 0xA1 → 读数据」。例如读 0x7FC0 时，先发送
 * A0 7F C0，再用重复 START 发 A1。每接收一个中间字节，主机回复 ACK，
 * 芯片递增地址并发送下一字节。读完最后一个字节，主机回复 NACK，
 * 随后发 STOP。顺序读取可以跨页，驱动检查地址范围以避免读过阵列末尾。
 *
 * 四、页写入及完成判定
 * 写入帧为「START → 0xA0 → 内部地址高字节 → 低字节 → 数据 → STOP」。
 * 同一页可从任意字节位置开始写，最多写到该页末尾。继续发送数据时，
 * 芯片的页内地址会回卷并覆盖页首，所以驱动拒绝跨页写入。
 * STOP 触发内部写周期。此时芯片暂时不应答器件地址，主机可以间隔重发
 * 地址做 ACK 轮询。收到 ACK 表示器件已就绪，可以开始下一次访问。
 * 写入前需让 WP 保持低电平。总线传输成功或轮询收到 ACK 后，自检仍会
 * 重新按地址读取，并逐字节比较，以确认数据确实写进存储阵列。
 *
 * 参考：Shanghai Belling BL24C256A 数据手册，写保护、页写入、
 * ACK 轮询、随机读取和顺序读取章节。
 */

#include "bl24c256.h"
#include "i2c.h"
#include "cmsis_os2.h"
#include <string.h>

/* 原理图中 A0、A1、A2 接地，7 位 I²C 地址为 0x50。
 * STM32 HAL 接收左移一位的地址，读写位由 HAL 设置。 */
#define EEPROM_ADDRESS      (0x50U << 1)
/* 器件容量为 32 KiB，使用 16 位内部字节地址，页大小为 64 字节。 */
#define EEPROM_CAPACITY     0x8000U
#define EEPROM_PAGE_SIZE    64U
#define TRANSFER_TIMEOUT_MS 20U

/**
 * @brief 在 RTOS 任务中轮询器件地址，应答后即可继续访问 EEPROM。
 * @return 收到 ACK 时返回 HAL_OK，轮询期限内未收到 ACK 时返回 HAL_TIMEOUT。
 */
HAL_StatusTypeDef BL24C256_WaitReady(void)
{
  uint32_t start = HAL_GetTick();
  do {
    /* EEPROM 在内部写入周期内不会应答器件地址。每轮探测一次，
     * 收到 ACK 后即可继续读取或发出下一次写操作。 */
    if (HAL_I2C_IsDeviceReady(&hi2c1, EEPROM_ADDRESS, 1U, TRANSFER_TIMEOUT_MS) == HAL_OK) {
      return HAL_OK;
    }
    osDelay(1U);
  } while ((uint32_t)(HAL_GetTick() - start) < TRANSFER_TIMEOUT_MS);
  return HAL_TIMEOUT;
}

/**
 * @brief 设置内部地址，再通过重复 START 从该地址连续读取。
 * @param address 起始字节地址，范围为 0x0000～0x7FFF。
 * @param data 输出缓冲区，至少可容纳 length 字节。仅在 HAL_OK 时使用结果。
 * @param length 要读取的字节数，至少为 1，可跨页，须在芯片容量内。
 * @return 读取成功返回 HAL_OK，参数无效返回 HAL_ERROR。
 *         参数有效时返回 I²C 传输结果。
 */
HAL_StatusTypeDef BL24C256_Read(uint32_t address, uint8_t *data, uint16_t length)
{
  /* 连续读允许跨页。校验完整范围后再把地址转成 HAL 所需的 16 位。 */
  if (data == NULL || length == 0U || address >= EEPROM_CAPACITY ||
      length > EEPROM_CAPACITY - address) {
    return HAL_ERROR;
  }
  /* HAL 先发送内部地址，再用重复起始切换为读方向并接收数据。 */
  return HAL_I2C_Mem_Read(&hi2c1, EEPROM_ADDRESS, (uint16_t)address,
                          I2C_MEMADD_SIZE_16BIT, data, length, TRANSFER_TIMEOUT_MS);
}

/**
 * @brief 写入同一页内的数据，发出 STOP 后轮询 ACK，须在 RTOS 任务中调用。
 * @param address 起始字节地址，范围为 0x0000～0x7FFF。
 * @param data 待写入的数据，至少包含 length 字节。
 * @param length 待写字节数，范围为 1 到当前 64 字节页的剩余容量。
 * @return 传输成功且器件恢复应答时返回 HAL_OK，参数无效时返回 HAL_ERROR，
 *         传输失败或等待超时时返回对应的 HAL 状态。
 * @note 调用方负责保持 WP 为低电平、串行化 I²C1 访问及读回比对。
 */
HAL_StatusTypeDef BL24C256_WritePage(uint32_t address, const uint8_t *data, uint16_t length)
{
  uint8_t page[EEPROM_PAGE_SIZE];
  HAL_StatusTypeDef result;

  /* 页写入越过页尾会回卷并覆盖本页前面的字节。跨页写入需由调用方分段。 */
  if (data == NULL || length == 0U || address >= EEPROM_CAPACITY ||
      length > EEPROM_PAGE_SIZE - (address % EEPROM_PAGE_SIZE)) {
    return HAL_ERROR;
  }
  /* 本工程的 HAL 写入接口接收可写指针，复制到本地页缓冲区以接受常量数据。
   * 板上 WP 由 PD5 保持低电平，STOP 发出后 EEPROM 开始内部写入。 */
  memcpy(page, data, length);
  result = HAL_I2C_Mem_Write(&hi2c1, EEPROM_ADDRESS, (uint16_t)address,
                            I2C_MEMADD_SIZE_16BIT, page, length, TRANSFER_TIMEOUT_MS);
  if (result != HAL_OK) {
    return result;
  }
  return BL24C256_WaitReady();
}
