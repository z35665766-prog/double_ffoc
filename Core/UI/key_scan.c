/*
 * key_scan.c
 * 五路按键扫描：周期采样与消抖；按下事件锁存，松开仅清除实时状态。
 */
#include "key_scan.h"
#include "main.h"
#include "tim.h"
#include "cmsis_os2.h"
#include "FreeRTOS.h"
#include "task.h"

/* 按键默认为低电平按下；若硬件为高电平有效，将此宏改为 GPIO_PIN_SET。 */
#define KEY_PRESSED_LEVEL GPIO_PIN_RESET
#define KEY_SCAN_MS 5U
#define KEY_DEBOUNCE_MS 20U

KeyScanState g_keys = {0};

static GPIO_TypeDef * const keyPorts[KEY_COUNT] = {
  KEY1_GPIO_Port, KEY2_GPIO_Port, KEY3_GPIO_Port, KEY4_GPIO_Port, KEY5_GPIO_Port
};
static const uint16_t keyPins[KEY_COUNT] = {
  KEY1_Pin, KEY2_Pin, KEY3_Pin, KEY4_Pin, KEY5_Pin
};

/* 扫描任务入口：原始电平连续稳定 20 ms 才提交状态变化；长按不会反复产生事件。 */
static void KeyScan_Task(void *argument)
{
  uint8_t candidate[KEY_COUNT] = {0};
  uint32_t candidateSince[KEY_COUNT] = {0};
  uint32_t tickHz = osKernelGetTickFreq();
  uint32_t scanTicks = (tickHz * KEY_SCAN_MS + 999U) / 1000U;
  uint32_t debounceTicks = (tickHz * KEY_DEBOUNCE_MS + 999U) / 1000U;
  uint32_t nextWake = osKernelGetTickCount();
  (void)argument;

  for (;;) {
    uint32_t now = osKernelGetTickCount();
    for (uint32_t i = 0; i < KEY_COUNT; ++i) {
      uint8_t pressed = (HAL_GPIO_ReadPin(keyPorts[i], keyPins[i]) == KEY_PRESSED_LEVEL);
      /* 候选电平再次变化时重新计时，按下和松开都经过消抖。 */
      if (pressed != candidate[i]) {
        candidate[i] = pressed;
        candidateSince[i] = now;
      }
      if ((pressed != g_keys.state[i]) &&
          ((uint32_t)(now - candidateSince[i]) >= debounceTicks)) {
        /* 状态变化与事件置位一起提交；松开时保留已产生的事件标志。 */
        taskENTER_CRITICAL();
        g_keys.state[i] = pressed;
        if (pressed) {
          g_keys.flag[i] = 1U;
        }
        taskEXIT_CRITICAL();
        if (i == KEY_1) {
          uint32_t halfPeriod = (__HAL_TIM_GET_AUTORELOAD(&htim3) + 1U) / 2U;
          __HAL_TIM_SET_COMPARE(&htim3, TIM_CHANNEL_4, pressed ? halfPeriod : 0U);
        }
      }
    }
    /* 按绝对唤醒时刻扫描，避免把本轮执行时间累积到扫描周期中。 */
    nextWake += scanTicks;
    osDelayUntil(nextWake);
  }
}

/* 在内核初始化后、调度启动前创建任务；栈大小单位为字节，创建失败进入错误处理。 */
void KeyScan_CreateTask(void)
{
  static const osThreadAttr_t attributes = {
    .name = "keyScan", .stack_size = 512U, .priority = osPriorityNormal
  };
  if (osThreadNew(KeyScan_Task, NULL, &attributes) == NULL) {
    Error_Handler();
  }
}

/* 消费指定按键事件：临界区内完成读取和清零，避免与扫描任务同时修改造成事件丢失。 */
uint8_t KeyScan_TakePress(KeyId key)
{
  uint8_t pending;
  if ((unsigned)key >= KEY_COUNT) {
    return 0U;
  }
  taskENTER_CRITICAL();
  pending = g_keys.flag[key];
  g_keys.flag[key] = 0U;
  taskEXIT_CRITICAL();
  return pending;
}
