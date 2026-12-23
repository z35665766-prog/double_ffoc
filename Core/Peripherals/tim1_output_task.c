#include "tim1_output_task.h"
#include "adc.h"
#include "tim.h"
#include "cmsis_os2.h"
#include "mt6816.h"
#include "commutation_log.h"
#include "motor_ramp.h"
#include "motor_select.h"

#define ADC_SAMPLE_MARGIN_PERCENT 10U
#define ADC_MIN_SAMPLE_PERMILLE 250U
#define COMMUTATION_BLANK_US 100U
#define COMMUTATION_FLAG 1U
#define ENCODER_ANGLE_FLAG 2U
#define ENCODER_POLE_PAIRS 21U
#define ENCODER_COUNTS_PER_REV 16384U
/* Initial step-0 electrical boundary estimated from the VOFA capture (239 deg). */
#define ENCODER_ZERO_COUNTS 10877U
#define ENCODER_DUTY_PERCENT 10U
#define ENCODER_RUN_MS 10000U
#define ENCODER_MAX_STEP_US 120000U

volatile uint32_t g_tim1CommandStepUs;
volatile uint32_t g_tim1ActualStepUs;
/* Open-loop startup: ramped duty and commutation step time. */
volatile Tim1CommutationMode g_tim1CommutationMode = TIM1_COMMUTATION_OPEN_LOOP;

static osThreadId_t outputTask;

enum { PHASE_U, PHASE_V, PHASE_W };

static const uint32_t highChannels[] = { TIM_CHANNEL_1, TIM_CHANNEL_2, TIM_CHANNEL_3 };
static GPIO_TypeDef *const lowPorts[] = { GPIOA, GPIOB, GPIOB };
static const uint16_t lowPins[] = { GPIO_PIN_7, GPIO_PIN_0, GPIO_PIN_1 };

static const struct {
  uint8_t high;
  uint8_t low;
} steps[] = {
  { PHASE_U, PHASE_V },
  { PHASE_U, PHASE_W },
  { PHASE_V, PHASE_W },
  { PHASE_V, PHASE_U },
  { PHASE_W, PHASE_U },
  { PHASE_W, PHASE_V }
};

static void Tim1Output_DisableBridge(void)
{
  HAL_GPIO_WritePin(GPIOA, GPIO_PIN_7, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(GPIOB, GPIO_PIN_0 | GPIO_PIN_1, GPIO_PIN_RESET);
  __HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_1, 0U);
  __HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_2, 0U);
  __HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_3, 0U);
  /* Force the zero compare values active before enabling a lower output. */
  htim1.Instance->EGR = TIM_EGR_UG;
}

/* The captured CSV shows decreasing mechanical angle for our forward order. */
static int32_t Tim1Output_EncoderDelta(uint16_t previous, uint16_t current)
{
  int32_t delta = (int32_t)previous - (int32_t)current;
  if (delta > (int32_t)ENCODER_COUNTS_PER_REV / 2) delta -= (int32_t)ENCODER_COUNTS_PER_REV;
  else if (delta < -(int32_t)ENCODER_COUNTS_PER_REV / 2) delta += (int32_t)ENCODER_COUNTS_PER_REV;
  return delta * (int32_t)ENCODER_POLE_PAIRS;
}

static uint32_t Tim1Output_WaitEncoder(uint16_t *previous, int32_t *progress,
                                       uint32_t boundary, uint32_t timeoutUs)
{
  const uint32_t start = TIM5->CNT;
  while (TIM5->CNT - start < timeoutUs) {
    if (osThreadFlagsWait(ENCODER_ANGLE_FLAG, osFlagsWaitAny, 2U) != ENCODER_ANGLE_FLAG) return 0U;
    const uint16_t angle = MT6816_LatestAngle();
    if (angle == UINT16_MAX) return 0U;
    *progress += Tim1Output_EncoderDelta(*previous, angle);
    *previous = angle;
    /* Never skip an entire sector or advance for a reverse movement. */
    if (*progress >= (int32_t)(boundary + ENCODER_COUNTS_PER_REV / 6U)) return 0U;
    if (*progress >= (int32_t)boundary) return COMMUTATION_FLAG;
  }
  return 0U;
}

void Tim1Output_OnTimerCompare(void)
{
  CLEAR_BIT(TIM5->DIER, TIM_DIER_CC2IE);
  TIM5->SR = ~TIM_SR_CC2IF;
  (void)osThreadFlagsSet(outputTask, COMMUTATION_FLAG);
}

static void Tim1Output_Task(void *argument)
{
  const uint32_t stepCount = sizeof(steps) / sizeof(steps[0]);
  const uint32_t period = __HAL_TIM_GET_AUTORELOAD(&htim1) + 1U;
  const uint32_t tickHz = osKernelGetTickFreq();
  uint32_t step = 0U;
  uint32_t previousStepStart = 0U;
  uint8_t encoderActive = 0U;
  uint16_t encoderPrevious = 0U;
  int32_t encoderProgress = 0;
  uint32_t encoderSteps = 0U;
  (void)argument;

  /* Keep the bridge off during the ADC zero-current calibration. */
  while (!g_adcStats.currentZeroReady) {
    (void)osDelay(1U);
  }
  /* 未选择电机 A 时不启动桥臂输出。 */
  const MotorSelect select = g_motorSelect;
  if (select != MOTOR_SELECT_A && select != MOTOR_SELECT_BOTH) {
    Tim1Output_DisableBridge();
    osThreadExit();
  }
  if (HAL_TIM_PWM_Start(&htim1, TIM_CHANNEL_1) != HAL_OK ||
      HAL_TIM_PWM_Start(&htim1, TIM_CHANNEL_2) != HAL_OK ||
      HAL_TIM_PWM_Start(&htim1, TIM_CHANNEL_3) != HAL_OK) {
    Error_Handler();
  }

  outputTask = osThreadGetId();
  const Tim1CommutationMode mode = g_tim1CommutationMode;
  const uint32_t runMs = mode == TIM1_COMMUTATION_ENCODER ?
                         ENCODER_RUN_MS : MotorRamp_RunMs();
  const uint32_t rampStart = TIM5->CNT;
  for (;;) {
    Tim1Output_DisableBridge();

    /* TIM5 is the existing 1 MHz free-running counter. */
    const uint32_t blankStart = TIM5->CNT;
    const uint16_t capturedAngle = MT6816_CaptureAngle();
    CommutationLog_Record(capturedAngle);
    while (TIM5->CNT - blankStart < COMMUTATION_BLANK_US) {
    }

    const uint32_t commandTimeMs = (TIM5->CNT - rampStart) / 1000U;
    if (mode == TIM1_COMMUTATION_ENCODER && !encoderActive) {
      if (capturedAngle == UINT16_MAX) break;
      /* Map the absolute mechanical angle to the calibrated electrical sector. */
      const uint32_t electrical = ((ENCODER_COUNTS_PER_REV - capturedAngle) * ENCODER_POLE_PAIRS) %
                                  ENCODER_COUNTS_PER_REV;
      const uint32_t phase = (electrical + ENCODER_COUNTS_PER_REV - ENCODER_ZERO_COUNTS) %
                             ENCODER_COUNTS_PER_REV;
      step = phase * stepCount / ENCODER_COUNTS_PER_REV;
      encoderPrevious = capturedAngle;
      encoderProgress = (int32_t)phase;
      encoderSteps = step + 1U;
      encoderActive = 1U;
      (void)osThreadFlagsClear(ENCODER_ANGLE_FLAG);
      MT6816_SetAngleListener(outputTask, ENCODER_ANGLE_FLAG);
    }
    const uint32_t stepUs = MotorRamp_StepUs(commandTimeMs);
    const uint32_t dutyPermille = mode == TIM1_COMMUTATION_ENCODER ?
                                  ENCODER_DUTY_PERCENT * 10U : MotorRamp_DutyPermille(commandTimeMs);
    /* Track the PWM falling edge, retaining the initial 25% trigger position. */
    uint32_t samplePermille = dutyPermille + ADC_SAMPLE_MARGIN_PERCENT * 10U;
    if (samplePermille < ADC_MIN_SAMPLE_PERMILLE) {
      samplePermille = ADC_MIN_SAMPLE_PERMILLE;
    }
    __HAL_TIM_SET_COMPARE(&htim1, TIM_CHANNEL_4, period * samplePermille / MOTOR_RAMP_DUTY_SCALE);
    const uint32_t duty = (period * dutyPermille + MOTOR_RAMP_DUTY_SCALE / 2U) / MOTOR_RAMP_DUTY_SCALE;
    HAL_GPIO_WritePin(lowPorts[steps[step].low], lowPins[steps[step].low], GPIO_PIN_SET);
    __HAL_TIM_SET_COMPARE(&htim1, highChannels[steps[step].high], duty);
    htim1.Instance->EGR = TIM_EGR_UG;
    const uint32_t stepStart = TIM5->CNT;
    g_tim1ActualStepUs = g_tim1CommandStepUs != 0U ? stepStart - previousStepStart : 0U;
    g_tim1CommandStepUs = stepUs;
    previousStepStart = stepStart;

    uint32_t flags;
    if (encoderActive) {
      const uint32_t boundary = (encoderSteps * ENCODER_COUNTS_PER_REV + stepCount - 1U) / stepCount;
      const uint32_t elapsedUs = TIM5->CNT - rampStart;
      if (elapsedUs >= runMs * 1000U) break;
      const uint32_t remainingUs = runMs * 1000U - elapsedUs;
      const uint32_t timeoutUs = remainingUs < ENCODER_MAX_STEP_US ? remainingUs : ENCODER_MAX_STEP_US;
      flags = Tim1Output_WaitEncoder(&encoderPrevious, &encoderProgress, boundary, timeoutUs);
      ++encoderSteps;
    } else {
      /* Wake for the start of the blanking interval. The step time includes it. */
      const uint32_t deadline = stepStart + stepUs - COMMUTATION_BLANK_US;
      const uint32_t timeout = (stepUs * tickHz + 999999U) / 1000000U + 2U;
      (void)osThreadFlagsClear(COMMUTATION_FLAG);
      TIM5->CCR2 = deadline;
      TIM5->SR = ~TIM_SR_CC2IF;
      SET_BIT(TIM5->DIER, TIM_DIER_CC2IE);
      if ((int32_t)(TIM5->CNT - deadline) >= 0) {
        TIM5->EGR = TIM_EGR_CC2G;
      }
      flags = osThreadFlagsWait(COMMUTATION_FLAG, osFlagsWaitAny, timeout);
    }
    const uint32_t elapsedMs = (TIM5->CNT - rampStart) / 1000U;
    if (flags != COMMUTATION_FLAG || elapsedMs >= runMs) {
      break;
    }

    if (++step == stepCount) {
      step = 0U;
    }
  }
  CLEAR_BIT(TIM5->DIER, TIM_DIER_CC2IE);
  Tim1Output_DisableBridge();
  MT6816_SetAngleListener(NULL, 0U);
  g_tim1CommandStepUs = 0U;
  g_tim1ActualStepUs = 0U;
  CommutationLog_Finish();
  osThreadExit();
}

void Tim1Output_CreateTask(void)
{
  static const osThreadAttr_t attributes = {
    .name = "tim1Output", .stack_size = 512U, .priority = osPriorityNormal
  };

  if (osThreadNew(Tim1Output_Task, NULL, &attributes) == NULL) {
    Error_Handler();
  }
}
