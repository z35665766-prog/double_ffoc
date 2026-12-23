#ifndef BL24C256_H
#define BL24C256_H

#include "stm32h7xx_hal.h"

/* 在任务上下文轮询器件地址，收到 ACK 时返回 HAL_OK。 */
HAL_StatusTypeDef BL24C256_WaitReady(void);
/* address 是芯片内的字节地址。连续读取允许跨页，data 至少有 length 字节。 */
HAL_StatusTypeDef BL24C256_Read(uint32_t address, uint8_t *data, uint16_t length);
/* 在任务上下文写入同一 64 字节页内的数据并等待器件应答。
 * 调用方负责串行化 I2C1 访问及读回校验。 */
HAL_StatusTypeDef BL24C256_WritePage(uint32_t address, const uint8_t *data, uint16_t length);

#endif
