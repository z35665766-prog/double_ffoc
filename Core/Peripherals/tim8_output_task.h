#ifndef TIM8_OUTPUT_TASK_H
#define TIM8_OUTPUT_TASK_H

#include <stdint.h>

/* 电机 B 命令/实际换相步长（us），调试器可观察。 */
extern volatile uint32_t g_tim8CommandStepUs;
extern volatile uint32_t g_tim8ActualStepUs;

void Tim8Output_CreateTask(void);
void Tim8Output_OnTimerCompare(void);

#endif /* TIM8_OUTPUT_TASK_H */
