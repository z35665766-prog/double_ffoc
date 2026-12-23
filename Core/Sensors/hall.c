/*
 * 三相数字霍尔信号采集
 *
 * 板载 A/B/C 接 PD2/PD3/PD4，遥测读取三位 GPIO 编码。
 * 外部 U/V/W 接 PE3/PE4/PE0。遥测使用原始 GPIO 电平，TIM5 每 50 us
 * 采样一次，经两次采样确认电平变化后估算带方向的转速。
 */
#include "hall.h"
#include "main.h"

uint8_t Hall_ReadOnboard(void)
{
  /* 一次读取 GPIOD->IDR 得到 A/B/C 三相电平，依次编码到 bit 2/1/0。 */
  uint32_t pins = GPIOD->IDR;
  return (uint8_t)(((pins & HAL_A_Pin) ? 4U : 0U) |
                   ((pins & HAL_B_Pin) ? 2U : 0U) |
                   ((pins & HAL_C_Pin) ? 1U : 0U));
}

/* 一次读取 GPIOE->IDR 得到 U/V/W 原始电平，依次编码到 bit 2/1/0。 */
uint8_t Hall_ReadExternal(void)
{
  uint32_t pins = GPIOE->IDR;
  return (uint8_t)(((pins & HAL_A_B_Pin) ? 4U : 0U) |
                   ((pins & HAL_B_B_Pin) ? 2U : 0U) |
                   ((pins & HAL_C_B_Pin) ? 1U : 0U));
}

/* 外部霍尔每转每相产生 5 个上升沿。TIM5 的计数单位为微秒。 */
#define HALL_RISES_PER_REV 5U
#define HALL_MAX_PERIOD_US 3000000U
static const uint32_t hallPins[] = {HAL_A_B_Pin, HAL_B_B_Pin, HAL_C_B_Pin};
static uint32_t hallPrevious, hallStable;
/* 从轴端看，U → V → W 的上升沿顺序对应顺时针，转速为正。 */
static volatile int32_t hallSignedPeriodSumUs;

/* GPIO 初始化完成后设置外部霍尔电平基线。 */
void ExternalHallSpeed_Init(void)
{
  hallPrevious = hallStable = GPIOE->IDR;
}

/* 在 TIM5 ISR 内采样。某相连续两次采样一致后才接受电平变化，
 * 用同相相邻上升沿的时间差计算周期，用三相上升沿顺序判断转向。 */
void Hall_ExternalOnTimer(uint32_t now)
{
  static uint32_t lastRise[3], period[3], seen, lastChange;
  static int lastPhase = -1, sequenceDirection;
  uint32_t pins = GPIOE->IDR;
  uint32_t changed = (pins ^ hallStable) & ~(pins ^ hallPrevious) &
                     (HAL_A_B_Pin | HAL_B_B_Pin | HAL_C_B_Pin);
  hallPrevious = pins;
  hallStable ^= changed;
  if (changed) {
    lastChange = now;
    uint32_t rising = changed & pins;
    if ((changed & (changed - 1U)) != 0U) {
      /* A skipped Hall state makes the order ambiguous. Reacquire. */
      lastPhase = -1;
      sequenceDirection = 0;
      seen = 0;
      period[0] = period[1] = period[2] = 0;
      hallSignedPeriodSumUs = 0;
      return;
    }
    for (int i = 0; i < 3; ++i) {
      if (rising & hallPins[i]) {
        int direction = 0;
        if (lastPhase >= 0 && lastPhase != i)
          direction = (i == (lastPhase + 1) % 3) ? 1 : -1;
        if (direction != sequenceDirection || i == lastPhase) {
          /* Never use a period spanning a reversal for speed. */
          if (sequenceDirection || i == lastPhase) {
            seen = 0;
            period[0] = period[1] = period[2] = 0;
            hallSignedPeriodSumUs = 0;
          }
          sequenceDirection = direction;
        }
        lastPhase = i;
        uint32_t elapsed = now - lastRise[i];
        period[i] = (seen & hallPins[i]) && elapsed <= HALL_MAX_PERIOD_US ? elapsed : 0U;
        lastRise[i] = now;
        seen |= hallPins[i];
      }
    }
  }
  if (!seen) return;
  uint32_t sum = period[0] + period[1] + period[2];
  uint32_t timeout = sum / 3U; /* allow one complete Hall cycle without edges */
  if (timeout < 200000U) timeout = 200000U;
  if (!sum || !period[0] || !period[1] || !period[2]) timeout = HALL_MAX_PERIOD_US;
  if (now - lastChange > timeout) {
    lastPhase = -1;
    sequenceDirection = 0;
    seen = 0;
    period[0] = period[1] = period[2] = 0;
    hallSignedPeriodSumUs = 0;
    return;
  }
  /* Exclude stale phase measurements if a wire stops toggling. */
  if (changed || hallSignedPeriodSumUs) {
    for (unsigned i = 0; i < 3; ++i) {
      if (!period[i] || now - lastRise[i] > 2U * period[i]) {
        hallSignedPeriodSumUs = 0;
        return;
      }
    }
    hallSignedPeriodSumUs = sequenceDirection * (int32_t)sum;
  }
}

/* 读取 ISR 发布的三相周期和。周期无效或边沿超时时返回 0。 */
float ExternalHallSpeed_Rpm(void)
{
  int32_t sum = hallSignedPeriodSumUs;
  return sum ? (3.0f * 60000000.0f / HALL_RISES_PER_REV) / sum : 0.0f;
}
