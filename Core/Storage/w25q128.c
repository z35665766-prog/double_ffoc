/*
 * W25Q128JVSIQ SPI NOR Flash 工作原理
 *
 * 一、存储阵列与擦写
 * 芯片用存储单元的电荷状态保存数据，断电后仍能保留。容量为 128 Mbit
 *（16 MiB），24 位字节地址覆盖 0x000000～0xFFFFFF。阵列按 256 字节分页，
 * 按 4 KiB 划分最小擦除扇区。读取可以从任意字节开始并连续跨页。
 * 编程只能把选中的位从 1 改成 0。若要把 0 恢复为 1，需擦除整个扇区，
 * 擦除后扇区中每个字节读作 0xFF。擦除涉及扇区内的其他数据，
 * 因此本驱动只提供读取和页编程，调用方负责准备已擦除的区域。
 *
 * 二、板上接线与 SPI 事务
 * STM32 使用 SPI1，PD6 为 CS#，PB3 为 SCLK，PD7 为 MOSI（接 DI/IO0），
 * PB4 为 MISO（接 DO/IO1）。WP# 和 HOLD#/RESET# 在板上接 VDD，
 * 本工程使用标准 SPI（1-1-1），时钟为模式 0（CPOL=0，CPHA=0），
 * 每帧 8 位，高位先发。
 * 主机拉低 CS# 开始一条命令，在同一片选内依次移入操作码、地址和数据。
 * CS# 拉高结束事务，Flash 释放 MISO。SPI 收发同步，读取时主机仍须
 * 发送占位字节以产生时钟，用 MISO 上返回的字节填充读缓冲区。
 *
 * 三、读数据和识别芯片
 * JEDEC ID 读取帧为「CS# 低 → 9Fh → 3 个字节的时钟 → CS# 高」，
 * 本板预期收到 EFh、40h、18h。普通读取帧为
 *「CS# 低 → 03h → A23:A16 → A15:A8 → A7:A0 → 逐字节接收 → CS# 高」。
 * 03h 在地址结束后立刻输出第一个数据字节，芯片每输出一字节就递增地址。
 * 例如读取自检地址 0xFFF000 时，MOSI 先发送 03 FF F0 00。
 *
 * 四、页编程及完成判定
 * 先单独发送 06h 置位状态寄存器 1 的 WEL（bit 1），再发 05h 确认。
 * 随后发送「02h → 三个地址字节 → 待写数据」，CS# 拉高时开始内部编程。
 * 从任意页内地址写起，数据都必须停在该页末尾。芯片会把超出页尾的数据
 * 回卷到当前页开头，因此驱动会提前拒绝跨页请求。需要写多页时，
 * 每页分别执行写使能和页编程。内部编程时用 05h 轮询 BUSY（bit 0），
 * BUSY 清零表示内部操作结束。自检再发 03h 读回，与原数据逐字节比较。
 * 4 KiB 扇区擦除命令 20h 同样需要写使能和 BUSY 轮询，自检只在全 0xFF
 * 的测试区执行页编程。
 *
 * 参考：Winbond W25Q128JV 数据手册，Status Registers 与 Instructions。
 */

#include "w25q128.h"
#include "spi.h"
#if !defined(BOOT_STAGE)
#include "cmsis_os2.h"
#endif
#include <string.h>

/* W25Q128JV 共 16 MiB，使用 24 位字节地址。页编程最大为 256 字节。 */
#define FLASH_CAPACITY       0x1000000U
#define FLASH_PAGE_SIZE      256U
#define TRANSFER_TIMEOUT_MS  20U

#define FLASH_READ_ID        0x9FU
#define FLASH_READ_STATUS    0x05U
#define FLASH_WRITE_ENABLE   0x06U
#define FLASH_READ_DATA      0x03U
#define FLASH_PAGE_PROGRAM   0x02U
#define FLASH_SECTOR_ERASE   0x20U
#define FLASH_BUSY           0x01U
#define FLASH_WRITE_LATCH    0x02U

/**
 * @brief 在一次 CS# 低电平期间完成 SPI1 全双工收发。
 * @param tx 待发送的命令、地址和数据，至少包含 size 字节。
 * @param rx 用于保存同一事务接收的数据，至少可容纳 size 字节。
 * @param size 收发字节数，单位为字节。
 * @return STM32 HAL 的传输状态。函数返回前会释放 CS#。
 */
static HAL_StatusTypeDef FlashTransfer(uint8_t *tx, uint8_t *rx, uint16_t size)
{
  HAL_StatusTypeDef result;
  /* PD6 为低有效片选。操作码、地址和数据必须在同一次片选内发送。
   * HAL 返回后统一拉高 CS，即使 SPI 传输超时也释放芯片。 */
  HAL_GPIO_WritePin(SPI1_CS_GPIO_Port, SPI1_CS_Pin, GPIO_PIN_RESET);
  result = HAL_SPI_TransmitReceive(&hspi1, tx, rx, size, TRANSFER_TIMEOUT_MS);
  HAL_GPIO_WritePin(SPI1_CS_GPIO_Port, SPI1_CS_Pin, GPIO_PIN_SET);
  return result;
}

/**
 * @brief 发送 05h，读取状态寄存器 1，用于检查 BUSY 和 WEL。
 * @param status 接收状态寄存器字节，仅在传输成功时更新。
 * @return STM32 HAL 的 SPI 传输状态。
 */
static HAL_StatusTypeDef FlashReadStatus(uint8_t *status)
{
  /* SPI 收发同步。发送 05h 后再发送一个占位字节，
   * 用这 8 个时钟读出状态寄存器 1。rx[0] 对应命令阶段，应丢弃。 */
  uint8_t tx[] = {FLASH_READ_STATUS, 0U};
  uint8_t rx[sizeof(tx)];
  HAL_StatusTypeDef result = FlashTransfer(tx, rx, sizeof(tx));
  if (result == HAL_OK) {
    *status = rx[1];
  }
  return result;
}

/**
 * @brief 在 RTOS 任务中轮询 BUSY，等待内部编程或擦除完成。
 * @param timeout 轮询的时间预算，单位为毫秒，每次 SPI 传输另有超时。
 * @return BUSY 清零时返回 HAL_OK，达到轮询时限时返回 HAL_TIMEOUT。
 *         SPI 传输失败时直接返回对应的 HAL 状态。
 */
HAL_StatusTypeDef W25Q128_WaitReady(uint32_t timeout)
{
  uint32_t start = HAL_GetTick();
  do {
    uint8_t status;
    HAL_StatusTypeDef result = FlashReadStatus(&status);
    if (result != HAL_OK) {
      return result;
    }
    /* 状态寄存器 1 的 bit 0 为 BUSY。清零后才能继续访问阵列。 */
    if ((status & FLASH_BUSY) == 0U) {
      return HAL_OK;
    }
    /* 每轮让出一个 RTOS tick。用无符号差值计算耗时，兼容 HAL tick 回绕。 */
#if defined(BOOT_STAGE)
    HAL_Delay(1U);
#else
    osDelay(1U);
#endif
  } while ((uint32_t)(HAL_GetTick() - start) < timeout);
  return HAL_TIMEOUT;
}

/**
 * @brief 使用 03h 从指定地址连续读取，可以跨页，调用前应确认芯片空闲。
 * @param address 起始字节地址，范围为 0x000000～0xFFFFFF。
 * @param data 输出缓冲区，至少可容纳 length 字节，传输成功后才更新。
 * @param length 单次读取 1～256 字节，整个范围须在芯片容量内。
 * @return 读取成功返回 HAL_OK，参数无效返回 HAL_ERROR。
 *         参数有效时返回 SPI 传输结果。
 */
HAL_StatusTypeDef W25Q128_Read(uint32_t address, uint8_t *data, uint16_t length)
{
  /* 03h 普通读取命令按高、中、低字节发送地址，地址后立即读取数据。
   * 初始化时补零的字节负责产生读数据所需的 SPI 时钟。 */
  uint8_t tx[4U + FLASH_PAGE_SIZE] = {
    FLASH_READ_DATA, (uint8_t)(address >> 16), (uint8_t)(address >> 8), (uint8_t)address
  };
  uint8_t rx[sizeof(tx)];
  HAL_StatusTypeDef result;
  /* 单次读取长度受本函数缓冲区限制，地址可跨页，但不能超过芯片末尾。 */
  if (data == NULL || length == 0U || length > FLASH_PAGE_SIZE ||
      address >= FLASH_CAPACITY || length > FLASH_CAPACITY - address) {
    return HAL_ERROR;
  }
  result = FlashTransfer(tx, rx, 4U + length);
  if (result == HAL_OK) {
    /* 前 4 个接收字节对应操作码和地址，真正的数据从 rx[4] 开始。 */
    memcpy(data, rx + 4U, length);
  }
  return result;
}

/**
 * @brief 执行写使能、页编程和 BUSY 轮询，须在 RTOS 任务中调用。
 * @param address 起始字节地址。调用方应先确保芯片空闲且目标区域已擦除。
 * @param data 待写入的数据，至少包含 length 字节。
 * @param length 待写字节数，范围为 1 到当前 256 字节页的剩余容量。
 * @return 内部编程结束时返回 HAL_OK，参数无效或 WEL 未置位时返回
 *         HAL_ERROR，传输故障或等待超时时返回对应的 HAL 状态。
 * @note 调用方负责串行化 SPI1 访问，并用 W25Q128_Read 读回比对。
 */
HAL_StatusTypeDef W25Q128_ProgramPage(uint32_t address, const uint8_t *data, uint16_t length)
{
  uint8_t enable = FLASH_WRITE_ENABLE;
  uint8_t tx[4U + FLASH_PAGE_SIZE] = {
    FLASH_PAGE_PROGRAM, (uint8_t)(address >> 16), (uint8_t)(address >> 8), (uint8_t)address
  };
  uint8_t rx[sizeof(tx)];
  uint8_t status;
  HAL_StatusTypeDef result;
  /* 页编程地址越过页尾会回卷到当前页开头，先检查当前页的剩余字节数。
   * NOR 编程只能把位从 1 改为 0，调用方负责准备已擦除的目标区域。 */
  if (data == NULL || length == 0U || address >= FLASH_CAPACITY ||
      length > FLASH_PAGE_SIZE - (address % FLASH_PAGE_SIZE)) {
    return HAL_ERROR;
  }
  /* 06h 写使能必须单独发送。CS 拉高后，再读状态确认 WEL（bit 1）置位。 */
  result = FlashTransfer(&enable, rx, 1U);
  if (result != HAL_OK) {
    return result;
  }
  result = FlashReadStatus(&status);
  if (result != HAL_OK) {
    return result;
  }
  if ((status & FLASH_WRITE_LATCH) == 0U) {
    return HAL_ERROR;
  }
  /* 02h、24 位地址和待写数据一起发送，CS 拉高后开始内部编程。
   * SPI 传输成功只代表指令已发出，还要等 BUSY 清零并由调用方读回校验。 */
  memcpy(tx + 4U, data, length);
  result = FlashTransfer(tx, rx, 4U + length);
  if (result != HAL_OK) {
    return result;
  }
  return W25Q128_WaitReady(20U);
}

/**
 * @brief 发送 9Fh 读取芯片的 JEDEC ID。
 * @param id 输出缓冲区，至少有 3 字节，依次接收厂商、类型和容量代码。
 * @return STM32 HAL 的 SPI 传输状态。收到 HAL_OK 后可比对 ID 内容。
 */
HAL_StatusTypeDef W25Q128_ReadJedecId(uint8_t id[3])
{
  /* 9Fh 后依次返回厂商、存储器类型和容量代码。 */
  uint8_t tx[] = {FLASH_READ_ID, 0U, 0U, 0U};
  uint8_t rx[sizeof(tx)];
  HAL_StatusTypeDef result = FlashTransfer(tx, rx, sizeof(tx));
  if (result == HAL_OK) {
    memcpy(id, rx + 1U, 3U);
  }
  return result;
}

HAL_StatusTypeDef W25Q128_EraseSector(uint32_t address)
{
  uint8_t enable = FLASH_WRITE_ENABLE, status;
  uint8_t tx[] = {FLASH_SECTOR_ERASE, (uint8_t)(address >> 16),
                  (uint8_t)(address >> 8), (uint8_t)address};
  uint8_t rx[sizeof(tx)];
  if (address >= FLASH_CAPACITY || (address & 4095U)) return HAL_ERROR;
  if (FlashTransfer(&enable, rx, 1U) != HAL_OK || FlashReadStatus(&status) != HAL_OK ||
      (status & FLASH_WRITE_LATCH) == 0U) return HAL_ERROR;
  HAL_StatusTypeDef result = FlashTransfer(tx, rx, sizeof(tx));
  return result == HAL_OK ? W25Q128_WaitReady(600U) : result;
}
