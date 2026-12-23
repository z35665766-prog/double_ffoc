/*
 * motor_ramp.c
 * 双电机共用的开环启动斜坡：换相步长与占空比随运行时间变化。
 */
#include "motor_ramp.h"

#define INITIAL_STEP_US 30000U
#define DUTY_CHANGE_STEP_US 4000U
/* Ramp schedule compressed so the 0.45 ms step is reached at 19.85 s (< 20 s). */
#define DUTY_CHANGE_MS 3150U
#define DUTY_HOLD_MS 400U
#define INTERMEDIATE_STEP_US 3000U
#define SECOND_INTERMEDIATE_STEP_US 2000U
#define THIRD_INTERMEDIATE_STEP_US 1500U
#define FINAL_STEP_US 450U
#define INTERMEDIATE_RAMP_MS 1550U
#define SECOND_INTERMEDIATE_RAMP_MS 1550U
#define THIRD_INTERMEDIATE_RAMP_MS 1550U
#define THIRD_INTERMEDIATE_HOLD_MS 400U
#define ONE_MS_RAMP_MS 1550U
#define NINE_TENTHS_MS_RAMP_MS 1550U
#define EIGHT_TENTHS_MS_RAMP_MS 1550U
#define SEVEN_TENTHS_MS_RAMP_MS 1550U
#define SIX_TENTHS_MS_RAMP_MS 1550U
#define SIX_TENTHS_MS_HOLD_MS 400U
#define FIVE_FIFTY_US_RAMP_MS 1550U
#define FINAL_RAMP_MS 1550U
#define INTERMEDIATE_AT_MS (DUTY_CHANGE_MS + DUTY_HOLD_MS + INTERMEDIATE_RAMP_MS)
#define SECOND_INTERMEDIATE_AT_MS (INTERMEDIATE_AT_MS + SECOND_INTERMEDIATE_RAMP_MS)
#define THIRD_INTERMEDIATE_AT_MS (SECOND_INTERMEDIATE_AT_MS + THIRD_INTERMEDIATE_RAMP_MS)
#define DUTY_30_AT_MS (THIRD_INTERMEDIATE_AT_MS + THIRD_INTERMEDIATE_HOLD_MS)
#define ONE_MS_AT_MS (DUTY_30_AT_MS + ONE_MS_RAMP_MS)
#define NINE_TENTHS_MS_AT_MS (ONE_MS_AT_MS + NINE_TENTHS_MS_RAMP_MS)
#define EIGHT_TENTHS_MS_AT_MS (NINE_TENTHS_MS_AT_MS + EIGHT_TENTHS_MS_RAMP_MS)
#define SEVEN_TENTHS_MS_AT_MS (EIGHT_TENTHS_MS_AT_MS + SEVEN_TENTHS_MS_RAMP_MS)
#define SIX_TENTHS_MS_AT_MS (SEVEN_TENTHS_MS_AT_MS + SIX_TENTHS_MS_RAMP_MS)
#define DUTY_50_AT_MS (SIX_TENTHS_MS_AT_MS + SIX_TENTHS_MS_HOLD_MS)
#define FINAL_DUTY_AT_MS (DUTY_50_AT_MS + FIVE_FIFTY_US_RAMP_MS)
#define RAMP_DURATION_MS (FINAL_DUTY_AT_MS + FINAL_RAMP_MS)
#define FINAL_HOLD_MS 2000U
#define INITIAL_DUTY_PERCENT 10U
#define INTERMEDIATE_DUTY_PERCENT 15U
#define PRE_FINAL_DUTY_PERCENT 27U
#define DUTY_37_PERCENT 37U
#define DUTY_44_PERCENT 44U
#define DUTY_50_PERCENT 50U
#define FINAL_DUTY_PERCENT 67U

/* Elapsed time versus step interval, with slower acceleration near the target. */
static const struct {
  uint32_t timeMs;
  uint32_t stepUs;
} ramp[] = {
  { 0U, INITIAL_STEP_US },
  { 950U, 12000U },
  { 1570U, 6000U },
  { DUTY_CHANGE_MS, DUTY_CHANGE_STEP_US },
  { DUTY_CHANGE_MS + DUTY_HOLD_MS, DUTY_CHANGE_STEP_US },
  { INTERMEDIATE_AT_MS, INTERMEDIATE_STEP_US },
  { SECOND_INTERMEDIATE_AT_MS, SECOND_INTERMEDIATE_STEP_US },
  { THIRD_INTERMEDIATE_AT_MS, THIRD_INTERMEDIATE_STEP_US },
  { DUTY_30_AT_MS, THIRD_INTERMEDIATE_STEP_US },
  { ONE_MS_AT_MS, 1000U },
  { NINE_TENTHS_MS_AT_MS, 900U },
  { EIGHT_TENTHS_MS_AT_MS, 800U },
  { SEVEN_TENTHS_MS_AT_MS, 700U },
  { SIX_TENTHS_MS_AT_MS, 600U },
  { DUTY_50_AT_MS, 600U },
  { FINAL_DUTY_AT_MS, 550U },
  { RAMP_DURATION_MS, FINAL_STEP_US }
};

/* Keep the tested duty targets at their original commutation milestones. */
static const struct {
  uint32_t timeMs;
  uint32_t dutyPercent;
} dutyRamp[] = {
  { 0U, INITIAL_DUTY_PERCENT },
  { DUTY_CHANGE_MS, INTERMEDIATE_DUTY_PERCENT },
  { DUTY_30_AT_MS, PRE_FINAL_DUTY_PERCENT },
  { NINE_TENTHS_MS_AT_MS, DUTY_37_PERCENT },
  { SEVEN_TENTHS_MS_AT_MS, DUTY_44_PERCENT },
  { DUTY_50_AT_MS, DUTY_50_PERCENT },
  { FINAL_DUTY_AT_MS, FINAL_DUTY_PERCENT }
};

uint32_t MotorRamp_DutyPermille(uint32_t elapsedMs)
{
  for (uint32_t i = 1U; i < sizeof(dutyRamp) / sizeof(dutyRamp[0]); ++i) {
    if (elapsedMs < dutyRamp[i].timeMs) {
      const uint32_t startDuty = dutyRamp[i - 1U].dutyPercent * 10U;
      const uint32_t increase = dutyRamp[i].dutyPercent * 10U - startDuty;
      const uint32_t durationMs = dutyRamp[i].timeMs - dutyRamp[i - 1U].timeMs;
      const uint32_t progress = (elapsedMs - dutyRamp[i - 1U].timeMs) * MOTOR_RAMP_DUTY_SCALE / durationMs;
      /* Quadratic interpolation: small increments first, gradually larger ones. */
      return startDuty + increase * progress * progress / (MOTOR_RAMP_DUTY_SCALE * MOTOR_RAMP_DUTY_SCALE);
    }
  }
  return FINAL_DUTY_PERCENT * 10U;
}

uint32_t MotorRamp_StepUs(uint32_t elapsedMs)
{
  for (uint32_t i = 1U; i < sizeof(ramp) / sizeof(ramp[0]); ++i) {
    if (elapsedMs < ramp[i].timeMs) {
      const uint32_t elapsedInSegment = elapsedMs - ramp[i - 1U].timeMs;
      const uint32_t segmentMs = ramp[i].timeMs - ramp[i - 1U].timeMs;
      const uint32_t reductionUs = ramp[i - 1U].stepUs - ramp[i].stepUs;
      return ramp[i - 1U].stepUs - reductionUs * elapsedInSegment / segmentMs;
    }
  }
  return FINAL_STEP_US;
}

uint32_t MotorRamp_RunMs(void)
{
  return RAMP_DURATION_MS + FINAL_HOLD_MS;
}
