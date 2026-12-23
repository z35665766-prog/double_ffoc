/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    adc.c
  * @brief   This file provides code for the configuration
  *          of the ADC instances.
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2026 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "adc.h"

/* USER CODE BEGIN 0 */
#define ADC_MONITOR_SAMPLING_TIME ADC_SAMPLETIME_387CYCLES_5
#define ADC_BUS_DIVIDER_RATIO 10.0f /* 90 kOhm / 10 kOhm */
#define ADC_SCAN_COUNT 10U
#define ADC_CURRENT_CHANNEL_COUNT 8U

#include "cmsis_os2.h"
#include <string.h>
#include "hall.h"
#include "lookup_table.h"
#include "tim.h"
#include "tim1_output_task.h"
#include "commutation_log.h"
#include "net_config.h"
#include "net_task.h"
#include "mt6816.h"
#include "usbd_cdc_if.h"
#include <stdio.h>
#include <stdarg.h>
/* DMA1 uses one dedicated D2 SRAM cache line for all ten ADC channels. */
static uint16_t adcDma[16] __attribute__((at(0x30000000), aligned(32)));
volatile ADC_Values_t g_adcValues;
volatile ADC_Stats_t g_adcStats;
static osThreadId_t adcOwner;

/* USER CODE END 0 */

ADC_HandleTypeDef hadc1;
DMA_HandleTypeDef hdma_adc1;

/* ADC1 init function */
void MX_ADC1_Init(void)
{

  /* USER CODE BEGIN ADC1_Init 0 */

  /* USER CODE END ADC1_Init 0 */

  ADC_MultiModeTypeDef multimode = {0};
  ADC_ChannelConfTypeDef sConfig = {0};

  /* USER CODE BEGIN ADC1_Init 1 */

  /* USER CODE END ADC1_Init 1 */

  /** Common config
  */
  hadc1.Instance = ADC1;
  hadc1.Init.ClockPrescaler = ADC_CLOCK_ASYNC_DIV1;
  hadc1.Init.Resolution = ADC_RESOLUTION_16B;
  hadc1.Init.ScanConvMode = ADC_SCAN_ENABLE;
  hadc1.Init.EOCSelection = ADC_EOC_SINGLE_CONV;
  hadc1.Init.LowPowerAutoWait = DISABLE;
  hadc1.Init.ContinuousConvMode = DISABLE;
  hadc1.Init.NbrOfConversion = ADC_SCAN_COUNT;
  hadc1.Init.DiscontinuousConvMode = DISABLE;
  hadc1.Init.ExternalTrigConv = ADC_EXTERNALTRIG_T1_TRGO2;
  hadc1.Init.ExternalTrigConvEdge = ADC_EXTERNALTRIGCONVEDGE_RISING;
  hadc1.Init.ConversionDataManagement = ADC_CONVERSIONDATA_DMA_ONESHOT;
  hadc1.Init.Overrun = ADC_OVR_DATA_PRESERVED;
  hadc1.Init.LeftBitShift = ADC_LEFTBITSHIFT_NONE;
  hadc1.Init.OversamplingMode = DISABLE;
  hadc1.Init.Oversampling.Ratio = 1;
  if (HAL_ADC_Init(&hadc1) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure the ADC multi-mode
  */
  multimode.Mode = ADC_MODE_INDEPENDENT;
  if (HAL_ADCEx_MultiModeConfigChannel(&hadc1, &multimode) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Regular Channel
  */
  sConfig.Channel = ADC_CHANNEL_4;
  sConfig.Rank = ADC_REGULAR_RANK_9;
  /* VBUS 分压网络等效源阻抗为 18 kΩ，需要更长的采样时间。 */
  sConfig.SamplingTime = ADC_MONITOR_SAMPLING_TIME;
  sConfig.SingleDiff = ADC_SINGLE_ENDED;
  sConfig.OffsetNumber = ADC_OFFSET_NONE;
  sConfig.Offset = 0;
  sConfig.OffsetSignedSaturation = DISABLE;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Regular Channel
  */

  sConfig.Channel = ADC_CHANNEL_8;
  sConfig.Rank = ADC_REGULAR_RANK_10;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Regular Channel
  */
  sConfig.Channel = ADC_CHANNEL_10;
  sConfig.Rank = ADC_REGULAR_RANK_1;
  sConfig.SamplingTime = ADC_SAMPLETIME_1CYCLE_5;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Regular Channel
  */
  sConfig.Channel = ADC_CHANNEL_11;
  sConfig.Rank = ADC_REGULAR_RANK_2;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Regular Channel
  */
  sConfig.Channel = ADC_CHANNEL_14;
  sConfig.Rank = ADC_REGULAR_RANK_4;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Regular Channel
  */
  sConfig.Channel = ADC_CHANNEL_15;
  sConfig.Rank = ADC_REGULAR_RANK_5;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Regular Channel
  */
  sConfig.Channel = ADC_CHANNEL_16;
  sConfig.Rank = ADC_REGULAR_RANK_3;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Regular Channel
  */

  sConfig.Channel = ADC_CHANNEL_18;
  sConfig.Rank = ADC_REGULAR_RANK_6;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }
  /* Motor A and B DC-link current sensors on PA1 and PA6. */
  sConfig.Channel = ADC_CHANNEL_17;
  sConfig.Rank = ADC_REGULAR_RANK_7;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }
  sConfig.Channel = ADC_CHANNEL_3;
  sConfig.Rank = ADC_REGULAR_RANK_8;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN ADC1_Init 2 */

  /* USER CODE END ADC1_Init 2 */

}

void HAL_ADC_MspInit(ADC_HandleTypeDef* adcHandle)
{

  GPIO_InitTypeDef GPIO_InitStruct = {0};
  if(adcHandle->Instance==ADC1)
  {
  /* USER CODE BEGIN ADC1_MspInit 0 */

  /* USER CODE END ADC1_MspInit 0 */
    /* ADC1 clock enable */
    __HAL_RCC_ADC12_CLK_ENABLE();

    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_GPIOA_CLK_ENABLE();
    /**ADC1 GPIO Configuration
    PC0     ------> ADC1_INP10
    PC1     ------> ADC1_INP11
    PA0     ------> ADC1_INP16
    PA1     ------> ADC1_INP17
    PA2     ------> ADC1_INP14
    PA3     ------> ADC1_INP15
    PA4     ------> ADC1_INP18
    PA6     ------> ADC1_INP3
    PC4     ------> ADC1_INP4
    PC5     ------> ADC1_INP8
    */
    GPIO_InitStruct.Pin = IAA_Pin|IBA_Pin|VBUS_Pin|TEMP_Pin;
    GPIO_InitStruct.Mode = GPIO_MODE_ANALOG;
    GPIO_InitStruct.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOC, &GPIO_InitStruct);

    GPIO_InitStruct.Pin = ICA_Pin|IBUSA_Pin|IAB_Pin|IBB_Pin
                          |ICB_Pin|IBUSB_Pin;
    GPIO_InitStruct.Mode = GPIO_MODE_ANALOG;
    GPIO_InitStruct.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

    /* ADC1 DMA Init */
    /* ADC1 Init */
    hdma_adc1.Instance = DMA1_Stream0;
    hdma_adc1.Init.Request = DMA_REQUEST_ADC1;
    hdma_adc1.Init.Direction = DMA_PERIPH_TO_MEMORY;
    hdma_adc1.Init.PeriphInc = DMA_PINC_DISABLE;
    hdma_adc1.Init.MemInc = DMA_MINC_ENABLE;
    hdma_adc1.Init.PeriphDataAlignment = DMA_PDATAALIGN_HALFWORD;
    hdma_adc1.Init.MemDataAlignment = DMA_MDATAALIGN_HALFWORD;
    hdma_adc1.Init.Mode = DMA_NORMAL;
    hdma_adc1.Init.Priority = DMA_PRIORITY_HIGH;
    hdma_adc1.Init.FIFOMode = DMA_FIFOMODE_DISABLE;
    if (HAL_DMA_Init(&hdma_adc1) != HAL_OK)
    {
      Error_Handler();
    }

    __HAL_LINKDMA(adcHandle,DMA_Handle,hdma_adc1);

  /* USER CODE BEGIN ADC1_MspInit 1 */

  /* USER CODE END ADC1_MspInit 1 */
  }
}

void HAL_ADC_MspDeInit(ADC_HandleTypeDef* adcHandle)
{

  if(adcHandle->Instance==ADC1)
  {
  /* USER CODE BEGIN ADC1_MspDeInit 0 */

  /* USER CODE END ADC1_MspDeInit 0 */
    /* Peripheral clock disable */
    __HAL_RCC_ADC12_CLK_DISABLE();

    /**ADC1 GPIO Configuration
    PC0     ------> ADC1_INP10
    PC1     ------> ADC1_INP11
    PA0     ------> ADC1_INP16
    PA1     ------> ADC1_INP17
    PA2     ------> ADC1_INP14
    PA3     ------> ADC1_INP15
    PA4     ------> ADC1_INP18
    PA6     ------> ADC1_INP3
    PC4     ------> ADC1_INP4
    PC5     ------> ADC1_INP8
    */
    HAL_GPIO_DeInit(GPIOC, IAA_Pin|IBA_Pin|VBUS_Pin|TEMP_Pin);

    HAL_GPIO_DeInit(GPIOA, ICA_Pin|IBUSA_Pin|IAB_Pin|IBB_Pin
                          |ICB_Pin|IBUSB_Pin);

    /* ADC1 DMA DeInit */
    HAL_DMA_DeInit(adcHandle->DMA_Handle);
  /* USER CODE BEGIN ADC1_MspDeInit 1 */

  /* USER CODE END ADC1_MspDeInit 1 */
  }
}

/* USER CODE BEGIN 1 */
void HAL_ADC_ConvCpltCallback(ADC_HandleTypeDef *hadc)
{
  if (hadc->Instance == ADC1 && adcOwner) (void)osThreadFlagsSet(adcOwner, 1U);
}

/* USB CDC 和 UDP 共用一份采样格式。 */
static void ADC_OutputPrintf(const char *format, ...)
{
  char line[NET_MAX_PAYLOAD + 1U];
  va_list args;
  va_start(args, format);
  int length = vsnprintf(line, sizeof(line), format, args);
  va_end(args);
  if (length > 0 && length < (int)sizeof(line)) {
    (void)CDC_Transmit_FS((uint8_t *)line, (uint16_t)length);
    (void)Net_SendTelemetry(line, (uint16_t)length);
  }
}

static int ADC_ReadScan(uint16_t scan[ADC_SCAN_COUNT])
{
  (void)osThreadFlagsClear(1U);
  if (SCB->CCR & SCB_CCR_DC_Msk)
    SCB_CleanInvalidateDCache_by_Addr((uint32_t *)adcDma, sizeof(adcDma));
  if (HAL_ADC_Start_DMA(&hadc1, (uint32_t *)adcDma, ADC_SCAN_COUNT) != HAL_OK) Error_Handler();
  uint32_t completion = osThreadFlagsWait(1U, osFlagsWaitAny, 10U);
  if (HAL_ADC_Stop_DMA(&hadc1) != HAL_OK) Error_Handler();
  g_adcStats.lastAdcError = HAL_ADC_GetError(&hadc1);
  g_adcStats.lastDmaError = HAL_DMA_GetError(&hdma_adc1);
  if (completion != 1U) {
    ++g_adcStats.timeouts;
    return 0;
  }
  if (SCB->CCR & SCB_CCR_DC_Msk)
    SCB_InvalidateDCache_by_Addr((uint32_t *)adcDma, sizeof(adcDma));
  memcpy(scan, adcDma, ADC_SCAN_COUNT * sizeof(scan[0]));
  return 1;
}

static void ADC_Task(void *argument)
{
  uint32_t next = osKernelGetTickCount();
  uint32_t zeroSum[ADC_CURRENT_CHANNEL_COUNT] = {0};
  float offset[ADC_CURRENT_CHANNEL_COUNT] = {0};
  unsigned samples = 0U;
  const float ampsA = ADC_REFERENCE_VOLTS / (65535.0f * 0.044f);
  const float ampsB = ADC_REFERENCE_VOLTS / (65535.0f * 0.040f);
  /* 将毫秒向上取整到系统 tick。 */
  const uint32_t period = (osKernelGetTickFreq() * ADC_PRINT_PERIOD_MS + 999U) / 1000U;
  (void)argument;
  adcOwner = osThreadGetId();
  __HAL_RCC_D2SRAM1_CLK_ENABLE();
  /* 上电先校准 ADC 偏移和线性度。 */
  if (HAL_ADCEx_Calibration_Start(&hadc1, ADC_CALIB_OFFSET_LINEARITY,
                                 ADC_SINGLE_ENDED) != HAL_OK) Error_Handler();
  /* Run the sampling timebase before zero calibration turns the bridge on. */
  if (HAL_TIM_Base_Start(&htim1) != HAL_OK) Error_Handler();
  for (;;) {
    uint16_t scan[ADC_SCAN_COUNT];
    if (ADC_ReadScan(scan)) {
      ++g_adcStats.completedScans;
      /* 每组霍尔均由一次 GPIO 读取获得三相电平。 */
      const uint8_t hall = Hall_ReadOnboard();
      const uint8_t externalHall = Hall_ReadExternal();
      /* Six phase currents, two DC-link currents, bus voltage and temperature. */
      g_adcValues.IAA = scan[0];
      g_adcValues.IBA = scan[1];
      g_adcValues.ICA = scan[2];
      g_adcValues.IAB = scan[3];
      g_adcValues.IBB = scan[4];
      g_adcValues.ICB = scan[5];
      g_adcValues.IBUSA = scan[6];
      g_adcValues.IBUSB = scan[7];
      g_adcValues.VBUS = scan[8];
      g_adcValues.TEM = scan[9];
      if (samples < ADC_CURRENT_ZERO_SAMPLES) {
        for (unsigned i = 0; i < ADC_CURRENT_CHANNEL_COUNT; ++i) zeroSum[i] += scan[i];
        if (++samples == ADC_CURRENT_ZERO_SAMPLES) {
          for (unsigned i = 0; i < ADC_CURRENT_CHANNEL_COUNT; ++i) offset[i] = (float)zeroSum[i] / ADC_CURRENT_ZERO_SAMPLES;
          g_adcStats.currentZeroReady = 1U;
        }
      }
      if (g_adcStats.currentZeroReady) {
        float current[6], temperature;
        char temperatureText[16], encoderText[MT6816_TELEMETRY_BYTES];
        for (unsigned i = 0; i < 6U; ++i)
          current[i] = ((float)scan[i] - offset[i]) * (i < 3U ? ampsA : ampsB);
        const float busCurrentA = ((float)scan[6] - offset[6]) * ampsA;
        const float busCurrentB = ((float)scan[7] - offset[7]) * ampsB;
        if (TC1047_Lookup(g_adcValues.TEM, &temperature))
          snprintf(temperatureText, sizeof(temperatureText), "%.1f", (double)temperature);
        else
          snprintf(temperatureText, sizeof(temperatureText), "nan");
        MT6816_FormatTelemetry(encoderText, sizeof(encoderText));
        const uint16_t commutationAngle = g_commutationAngleRaw;
        char commutationAngleText[6];
        if (commutationAngle == UINT16_MAX) {
          strcpy(commutationAngleText, "nan");
        } else {
          snprintf(commutationAngleText, sizeof(commutationAngleText), "%u", (unsigned)commutationAngle);
        }
        const unsigned commandStepUs = (unsigned)g_tim1CommandStepUs;
        const float busVolts = (float)scan[8] * ADC_REFERENCE_VOLTS * ADC_BUS_DIVIDER_RATIO / 65535.0f;
        /* I3/I7: raw DC-link currents. I17/I18: DC-link currents in A. */
        /* I9 retains the raw bus ADC value. I40 reports the scaled voltage. */
        ADC_OutputPrintf("%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%.3f,%.3f,%.3f,%s,"
                         "%u,%u,%u,%.3f,%.3f,nan,nan,nan,nan,nan,nan,nan,"
                         "%.3f,%.3f,%.3f,%u.%03u,%u,%s,%u,%u,%u,%.1f,%s,%.2f\n",
          (unsigned)scan[0], (unsigned)scan[1], (unsigned)scan[2], (unsigned)scan[6],
          (unsigned)scan[3], (unsigned)scan[4], (unsigned)scan[5], (unsigned)scan[7],
          (unsigned)g_adcValues.TEM, (unsigned)g_adcValues.VBUS,
          (double)current[3], (double)current[4], (double)current[5], temperatureText,
          (unsigned)((hall >> 2) & 1U), (unsigned)((hall >> 1) & 1U), (unsigned)(hall & 1U),
          (double)busCurrentA, (double)busCurrentB,
          (double)current[0], (double)current[1], (double)current[2],
          commandStepUs / 1000U, commandStepUs % 1000U, (unsigned)g_tim1ActualStepUs,
          commutationAngleText,
          (unsigned)((externalHall >> 2) & 1U), (unsigned)((externalHall >> 1) & 1U),
          (unsigned)(externalHall & 1U), (double)ExternalHallSpeed_Rpm(), encoderText,
          (double)busVolts);
      }
    }
    /* 使用绝对 tick 调度，超期后跳过已错过的遥测帧。 */
    next += period;
    if ((int32_t)(next - osKernelGetTickCount()) > 0) osDelayUntil(next);
    else next = osKernelGetTickCount();
  }
}

void ADC_CreateTask(void)
{
  /* CMSIS 任务栈大小以字节为单位。 */
  static const osThreadAttr_t attributes = {
    .name = "adcTask", .stack_size = 2048U, .priority = osPriorityBelowNormal
  };
  if (!osThreadNew(ADC_Task, NULL, &attributes)) Error_Handler();
}

/* USER CODE END 1 */

