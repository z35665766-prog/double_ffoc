#ifndef MOTOR_RAMP_H
#define MOTOR_RAMP_H

#include <stdint.h>

/* 电机 A/B 共用的开环启动斜坡：换相步长与占空比时间表。 */
#define MOTOR_RAMP_DUTY_SCALE 1000U

uint32_t MotorRamp_StepUs(uint32_t elapsedMs);
uint32_t MotorRamp_DutyPermille(uint32_t elapsedMs);
/* 斜坡总时长加上最终占空比保持时间，单位 ms。 */
uint32_t MotorRamp_RunMs(void);

#endif /* MOTOR_RAMP_H */
