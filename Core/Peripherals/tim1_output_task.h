#ifndef TIM1_OUTPUT_TASK_H
#define TIM1_OUTPUT_TASK_H

#include <stdint.h>

typedef enum {
  TIM1_COMMUTATION_OPEN_LOOP = 0,
  TIM1_COMMUTATION_ENCODER = 1
} Tim1CommutationMode;

/* Select before the motor starts. */
extern volatile Tim1CommutationMode g_tim1CommutationMode;
extern volatile uint32_t g_tim1CommandStepUs;
extern volatile uint32_t g_tim1ActualStepUs;

void Tim1Output_CreateTask(void);
void Tim1Output_OnTimerCompare(void);

#endif
