#ifndef W25Q128_H
#define W25Q128_H

#include "stm32h7xx_hal.h"

/* 输出 3 字节 JEDEC ID，依次为厂商、存储器类型和容量代码。 */
HAL_StatusTypeDef W25Q128_ReadJedecId(uint8_t id[3]);
/* 在任务上下文等待 BUSY 清零。timeout 单位为毫秒。 */
HAL_StatusTypeDef W25Q128_WaitReady(uint32_t timeout);
/* address 是芯片内的字节地址。单次读取 1～256 字节，允许跨页。 */
HAL_StatusTypeDef W25Q128_Read(uint32_t address, uint8_t *data, uint16_t length);
/* 在任务上下文调用。数据必须位于同一 256 字节页内，
 * 调用方负责准备擦除区、串行化 SPI1 访问及读回校验。 */
HAL_StatusTypeDef W25Q128_ProgramPage(uint32_t address, const uint8_t *data, uint16_t length);
/* 擦除起始地址对齐的 4 KiB 扇区，并等待 BUSY 清零。 */
HAL_StatusTypeDef W25Q128_EraseSector(uint32_t address);

#endif
