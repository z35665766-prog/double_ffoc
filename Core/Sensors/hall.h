#ifndef HALL_H
#define HALL_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 单次 GPIO 采样。A/B/C 或 U/V/W 分别占 bit 2/1/0。 */
uint8_t Hall_ReadOnboard(void);
uint8_t Hall_ReadExternal(void);

/* 在 GPIO 初始化后记录初始电平。TIM5 中断传入微秒计数进行采样。 */
void ExternalHallSpeed_Init(void);
void Hall_ExternalOnTimer(uint32_t now);
float ExternalHallSpeed_Rpm(void);

#ifdef __cplusplus
}
#endif

#endif /* HALL_H */
