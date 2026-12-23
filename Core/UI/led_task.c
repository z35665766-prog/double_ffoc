/*
 * led_task.c
 * 独立指示灯任务：LED1～LED3 每 500 ms 翻转，WORK 每秒翻转，ERROR 每两秒翻转。
 */
#include "led_task.h"
#include "main.h"
#include "cmsis_os2.h"

/* 每轮 500 ms，WORK 每两轮翻转一次，ERROR 每四轮翻转一次。 */
static void Led_Task(void *argument)
{
  uint32_t nextWake = osKernelGetTickCount();
  const uint32_t halfSecond = (osKernelGetTickFreq() + 1U) / 2U;
  uint8_t phase = 0U;
  (void)argument;

  for (;;) {
    if ((phase & 1U) == 0U) {
      HAL_GPIO_TogglePin(WORK_GPIO_Port, WORK_Pin);
    }
    /* 三路同属 GPIOE，每 500 ms 同时翻转，完整亮灭周期为 1 秒。 */
    HAL_GPIO_TogglePin(LED1_GPIO_Port, LED1_Pin | LED2_Pin | LED3_Pin);
    if (phase == 0U) {
      HAL_GPIO_TogglePin(ERROR_GPIO_Port, ERROR_Pin);
    }
    phase = (phase + 1U) & 3U;
    nextWake += halfSecond;
    osDelayUntil(nextWake);
  }
}

/* 创建普通优先级 LED 任务，统一拥有这些灯的周期翻转操作。 */
void Led_CreateTask(void)
{
  static const osThreadAttr_t attributes = {
    .name = "ledTask", .stack_size = 512U, .priority = osPriorityNormal
  };
  if (osThreadNew(Led_Task, NULL, &attributes) == NULL) {
    Error_Handler();
  }
}
