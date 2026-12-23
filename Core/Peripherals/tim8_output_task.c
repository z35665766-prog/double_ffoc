/*
 * tim8_output_task.c
 * 电机 B 六步驱动：TIM8 CH1/2/3 输出上桥 PWM，PA5/PB14/PB15 输出下桥 IO。
 * 换相顺序、步长与占空比时间表与电机 A 共用 motor_ramp。
 */
#include "tim8_output_task.h"
#include "adc.h"
#include "tim.h"
#include "cmsis_os2.h"
#include "motor_ramp.h"
#include "motor_select.h"

#define COMMUTATION_BLANK_US 100U
#define COMMUTATION_FLAG 1U

volatile uint32_t g_tim8CommandStepUs;
volatile uint32_t g_tim8ActualStepUs;

static osThreadId_t outputTask;

enum { PHASE_U, PHASE_V, PHASE_W };

static const uint32_t highChannels[] = { TIM_CHANNEL_1, TIM_CHANNEL_2, TIM_CHANNEL_3 };
/* PA5/PB14/PB15 对应 TIM8_CH1N/2N/3N 引脚，按普通 IO 控制下桥。 */
static GPIO_TypeDef *const lowPorts[] = { GPIOA, GPIOB, GPIOB };
static const uint16_t lowPins[] = { GPIO_PIN_5, GPIO_PIN_14, GPIO_PIN_15 };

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

static void Tim8Output_DisableBridge(void)
{
  HAL_GPIO_WritePin(GPIOA, GPIO_PIN_5, GPIO_PIN_RESET);
  HAL_GPIO_WritePin(GPIOB, GPIO_PIN_14 | GPIO_PIN_15, GPIO_PIN_RESET);
  __HAL_TIM_SET_COMPARE(&htim8, TIM_CHANNEL_1, 0U);
  __HAL_TIM_SET_COMPARE(&htim8, TIM_CHANNEL_2, 0U);
  __HAL_TIM_SET_COMPARE(&htim8, TIM_CHANNEL_3, 0U);
  /* Force the zero compare values active before enabling a lower output. */
  htim8.Instance->EGR = TIM_EGR_UG;
}

void Tim8Output_OnTimerCompare(void)
{
  CLEAR_BIT(TIM5->DIER, TIM_DIER_CC3IE);
  TIM5->SR = ~TIM_SR_CC3IF;
  (void)osThreadFlagsSet(outputTask, COMMUTATION_FLAG);
}

static void Tim8Output_Task(void *argument)
{
  const uint32_t stepCount = sizeof(steps) / sizeof(steps[0]);
  const uint32_t period = __HAL_TIM_GET_AUTORELOAD(&htim8) + 1U;
  const uint32_t tickHz = osKernelGetTickFreq();
  uint32_t step = 0U;
  uint32_t previousStepStart = 0U;
  (void)argument;

  /* Keep the bridge off during the ADC zero-current calibration. */
  while (!g_adcStats.currentZeroReady) {
    (void)osDelay(1U);
  }
  /* 未选择电机 B 时不启动桥臂输出。 */
  const MotorSelect select = g_motorSelect;
  if (select != MOTOR_SELECT_B && select != MOTOR_SELECT_BOTH) {
    Tim8Output_DisableBridge();
    osThreadExit();
  }
  if (HAL_TIM_PWM_Start(&htim8, TIM_CHANNEL_1) != HAL_OK ||
      HAL_TIM_PWM_Start(&htim8, TIM_CHANNEL_2) != HAL_OK ||
      HAL_TIM_PWM_Start(&htim8, TIM_CHANNEL_3) != HAL_OK) {
    Error_Handler();
  }

  outputTask = osThreadGetId();
  const uint32_t runMs = MotorRamp_RunMs();
  const uint32_t rampStart = TIM5->CNT;
  for (;;) {
    Tim8Output_DisableBridge();

    /* TIM5 is the existing 1 MHz free-running counter. */
    const uint32_t blankStart = TIM5->CNT;
    while (TIM5->CNT - blankStart < COMMUTATION_BLANK_US) {
    }

    const uint32_t commandTimeMs = (TIM5->CNT - rampStart) / 1000U;
    const uint32_t stepUs = MotorRamp_StepUs(commandTimeMs);
    const uint32_t dutyPermille = MotorRamp_DutyPermille(commandTimeMs);
    const uint32_t duty = (period * dutyPermille + MOTOR_RAMP_DUTY_SCALE / 2U) /
                          MOTOR_RAMP_DUTY_SCALE;
    HAL_GPIO_WritePin(lowPorts[steps[step].low], lowPins[steps[step].low], GPIO_PIN_SET);
    __HAL_TIM_SET_COMPARE(&htim8, highChannels[steps[step].high], duty);
    htim8.Instance->EGR = TIM_EGR_UG;
    const uint32_t stepStart = TIM5->CNT;
    g_tim8ActualStepUs = g_tim8CommandStepUs != 0U ? stepStart - previousStepStart : 0U;
    g_tim8CommandStepUs = stepUs;
    previousStepStart = stepStart;

    /* Wake for the start of the blanking interval. The step time includes it. */
    const uint32_t deadline = stepStart + stepUs - COMMUTATION_BLANK_US;
    const uint32_t timeout = (stepUs * tickHz + 999999U) / 1000000U + 2U;
    (void)osThreadFlagsClear(COMMUTATION_FLAG);
    TIM5->CCR3 = deadline;
    TIM5->SR = ~TIM_SR_CC3IF;
    SET_BIT(TIM5->DIER, TIM_DIER_CC3IE);
    if ((int32_t)(TIM5->CNT - deadline) >= 0) {
      TIM5->EGR = TIM_EGR_CC3G;
    }
    const uint32_t flags = osThreadFlagsWait(COMMUTATION_FLAG, osFlagsWaitAny, timeout);
    const uint32_t elapsedMs = (TIM5->CNT - rampStart) / 1000U;
    if (flags != COMMUTATION_FLAG || elapsedMs >= runMs) {
      break;
    }

    if (++step == stepCount) {
      step = 0U;
    }
  }
  CLEAR_BIT(TIM5->DIER, TIM_DIER_CC3IE);
  Tim8Output_DisableBridge();
  g_tim8CommandStepUs = 0U;
  g_tim8ActualStepUs = 0U;
  osThreadExit();
}

void Tim8Output_CreateTask(void)
{
  static const osThreadAttr_t attributes = {
    .name = "tim8Output", .stack_size = 512U, .priority = osPriorityNormal
  };

  if (osThreadNew(Tim8Output_Task, NULL, &attributes) == NULL) {
    Error_Handler();
  }
}
