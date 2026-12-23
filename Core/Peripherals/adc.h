/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file    adc.h
  * @brief   This file contains all the function prototypes for
  *          the adc.c file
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
/* Define to prevent recursive inclusion -------------------------------------*/
#ifndef __ADC_H__
#define __ADC_H__

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "main.h"

/* USER CODE BEGIN Includes */

/* USER CODE END Includes */

extern ADC_HandleTypeDef hadc1;

/* USER CODE BEGIN Private defines */
/* 十路原始 ADC 计数�??16 位范�?? 0~65535，尚未换算为电流、温度或电压�??
 * 字段顺序�?? VOFA 输出顺序，与 ADC 硬件扫描顺序不同�?? */
typedef struct {
  uint16_t IAA;    /* 电机 A �?? A 相电流，PC0 / ADC1_INP10 */
  uint16_t IBA;    /* 电机 A �?? B 相电流，PC1 / ADC1_INP11 */
  uint16_t ICA;    /* 电机 A �?? C 相电流，PA0 / ADC1_INP16 */
  uint16_t IBUSA;  /* 电机 A 母线电流，PA1 / ADC1_INP17 */
  uint16_t IAB;    /* 电机 B �?? A 相电流，PA2 / ADC1_INP14 */
  uint16_t IBB;    /* 电机 B �?? B 相电流，PA3 / ADC1_INP15 */
  uint16_t ICB;    /* 电机 B �?? C 相电流，PA4 / ADC1_INP18 */
  uint16_t IBUSB;  /* 电机 B 母线电流，PA6 / ADC1_INP3 */
  uint16_t TEM;    /* 外部温度采样，PC5 / ADC1_INP8，板上标记为 TEMP */
  uint16_t VBUS;   /* 总电源电压采样，PC4 / ADC1_INP4 */
} ADC_Values_t;
/* 采样和发送周期，单位 ms；默�?? 1000 Hz，实际受调度�?? USB 吞吐影响�?? */
#define ADC_PRINT_PERIOD_MS 1U
/* �??近一组完整扫描结果，�?? ADC 任务逐字段更新�??
 * volatile 防止优化掉读取，但不保证其他任务读取整个结构体的原子性�?? */
extern volatile ADC_Values_t g_adcValues;
/* Boot-time zero-current calibration for both sets of phase current telemetry. */
#define ADC_CURRENT_ZERO_SAMPLES 100U
#define ADC_REFERENCE_VOLTS 3.3f
/* Debugger diagnostics; these fields do not change the wire format. */
typedef struct {
  uint32_t completedScans;
  uint32_t timeouts;
  uint32_t lastAdcError;
  uint32_t lastDmaError;
  uint8_t currentZeroReady;
} ADC_Stats_t;
extern volatile ADC_Stats_t g_adcStats;

/* USER CODE END Private defines */

void MX_ADC1_Init(void);

/* USER CODE BEGIN Prototypes */
/* ADC/DMA 外设�?? RTOS 内核初始化后调用�??次，创建采样输出任务�?? */
void ADC_CreateTask(void);

/* USER CODE END Prototypes */

#ifdef __cplusplus
}
#endif

#endif /* __ADC_H__ */

