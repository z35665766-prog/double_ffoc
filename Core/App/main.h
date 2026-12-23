/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.h
  * @brief          : Header for main.c file.
  *                   This file contains the common defines of the application.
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
#ifndef __MAIN_H
#define __MAIN_H

#ifdef __cplusplus
extern "C" {
#endif

/* Includes ------------------------------------------------------------------*/
#include "stm32h7xx_hal.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */

/* USER CODE END Includes */

/* Exported types ------------------------------------------------------------*/
/* USER CODE BEGIN ET */

/* USER CODE END ET */

/* Exported constants --------------------------------------------------------*/
/* USER CODE BEGIN EC */

/* USER CODE END EC */

/* Exported macro ------------------------------------------------------------*/
/* USER CODE BEGIN EM */

/* USER CODE END EM */

/* Exported functions prototypes ---------------------------------------------*/
void Error_Handler(void);

/* USER CODE BEGIN EFP */

/* USER CODE END EFP */

/* Private defines -----------------------------------------------------------*/
#define HAL_A_B_Pin GPIO_PIN_3
#define HAL_A_B_GPIO_Port GPIOE

#define HAL_B_B_Pin GPIO_PIN_4
#define HAL_B_B_GPIO_Port GPIOE

#define WORK_Pin GPIO_PIN_13
#define WORK_GPIO_Port GPIOC
#define IAA_Pin GPIO_PIN_0
#define IAA_GPIO_Port GPIOC
#define IBA_Pin GPIO_PIN_1
#define IBA_GPIO_Port GPIOC
#define ICA_Pin GPIO_PIN_0
#define ICA_GPIO_Port GPIOA
#define IBUSA_Pin GPIO_PIN_1
#define IBUSA_GPIO_Port GPIOA
#define IAB_Pin GPIO_PIN_2
#define IAB_GPIO_Port GPIOA
#define IBB_Pin GPIO_PIN_3
#define IBB_GPIO_Port GPIOA
#define ICB_Pin GPIO_PIN_4
#define ICB_GPIO_Port GPIOA
#define IBUSB_Pin GPIO_PIN_6
#define IBUSB_GPIO_Port GPIOA
#define VBUS_Pin GPIO_PIN_4
#define VBUS_GPIO_Port GPIOC
#define TEMP_Pin GPIO_PIN_5
#define TEMP_GPIO_Port GPIOC
#define W5500NRST_Pin GPIO_PIN_7
#define W5500NRST_GPIO_Port GPIOE
#define LED1_Pin GPIO_PIN_8
#define LED1_GPIO_Port GPIOE
#define LED2_Pin GPIO_PIN_10
#define LED2_GPIO_Port GPIOE
#define LED3_Pin GPIO_PIN_12
#define LED3_GPIO_Port GPIOE
#define SPI2_CS_Pin GPIO_PIN_15
#define SPI2_CS_GPIO_Port GPIOE
#define KEY1_Pin GPIO_PIN_9
#define KEY1_GPIO_Port GPIOD
#define KEY2_Pin GPIO_PIN_10
#define KEY2_GPIO_Port GPIOD
#define KEY3_Pin GPIO_PIN_11
#define KEY3_GPIO_Port GPIOD
#define KEY4_Pin GPIO_PIN_12
#define KEY4_GPIO_Port GPIOD
#define KEY5_Pin GPIO_PIN_13
#define KEY5_GPIO_Port GPIOD
#define SPI3_CS_Pin GPIO_PIN_12
#define SPI3_CS_GPIO_Port GPIOC
#define HAL_A_Pin GPIO_PIN_2
#define HAL_A_GPIO_Port GPIOD
#define HAL_B_Pin GPIO_PIN_3
#define HAL_B_GPIO_Port GPIOD
#define HAL_C_Pin GPIO_PIN_4
#define HAL_C_GPIO_Port GPIOD
#define AT24WP_Pin GPIO_PIN_5
#define AT24WP_GPIO_Port GPIOD
#define SPI1_CS_Pin GPIO_PIN_6
#define SPI1_CS_GPIO_Port GPIOD
#define ERROR_Pin GPIO_PIN_5
#define ERROR_GPIO_Port GPIOB
#define HAL_C_B_Pin GPIO_PIN_0
#define HAL_C_B_GPIO_Port GPIOE

#define SPI4_CS_Pin GPIO_PIN_1
#define SPI4_CS_GPIO_Port GPIOE

/* USER CODE BEGIN Private defines */

/* USER CODE END Private defines */

#ifdef __cplusplus
}
#endif

#endif /* __MAIN_H */
