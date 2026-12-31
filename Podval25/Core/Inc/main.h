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
#include "stm32f1xx_hal.h"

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

void HAL_TIM_MspPostInit(TIM_HandleTypeDef *htim);

/* Exported functions prototypes ---------------------------------------------*/
void Error_Handler(void);

/* USER CODE BEGIN EFP */
/**
 * @brief Исключает из простоя время внешнего обработчика вместе с вложенными.
 * @param start Счётчик тактов ядра в начале обработчика.
 */
void AppCpu_IrqEnd(uint32_t start);

/* USER CODE END EFP */

/* Private defines -----------------------------------------------------------*/
#define ACS758_CURRENT_SENSE_Pin GPIO_PIN_0
#define ACS758_CURRENT_SENSE_GPIO_Port GPIOA
#define W25Q_CS_Pin GPIO_PIN_1
#define W25Q_CS_GPIO_Port GPIOA
#define RELAY2_HEAT_GUESS_Pin GPIO_PIN_2
#define RELAY2_HEAT_GUESS_GPIO_Port GPIOA
#define RELAY1_FAN_GUESS_Pin GPIO_PIN_3
#define RELAY1_FAN_GUESS_GPIO_Port GPIOA
#define W5500_CS_Pin GPIO_PIN_4
#define W5500_CS_GPIO_Port GPIOA
#define W5500_RST_Pin GPIO_PIN_0
#define W5500_RST_GPIO_Port GPIOB
#define LCD_RS_Pin GPIO_PIN_12
#define LCD_RS_GPIO_Port GPIOB
#define LCD_SCK_Pin GPIO_PIN_13
#define LCD_SCK_GPIO_Port GPIOB
#define LCD_RST_Pin GPIO_PIN_8
#define LCD_RST_GPIO_Port GPIOA
#define KEY_GUESS_Pin GPIO_PIN_11
#define KEY_GUESS_GPIO_Port GPIOA
#define CS_SDCARD_GUESS_Pin GPIO_PIN_12
#define CS_SDCARD_GUESS_GPIO_Port GPIOA
#define LED1_GUESS_Pin GPIO_PIN_15
#define LED1_GUESS_GPIO_Port GPIOA
#define LCD_CS_Pin GPIO_PIN_3
#define LCD_CS_GPIO_Port GPIOB
#define BEEP_GUESS_Pin GPIO_PIN_4
#define BEEP_GUESS_GPIO_Port GPIOB
#define LED2_GUESS_Pin GPIO_PIN_5
#define LED2_GUESS_GPIO_Port GPIOB
#define DHT_IN_bitbang_Pin GPIO_PIN_6
#define DHT_IN_bitbang_GPIO_Port GPIOB
#define DHT_OUT_bitbang_Pin GPIO_PIN_7
#define DHT_OUT_bitbang_GPIO_Port GPIOB

/* USER CODE BEGIN Private defines */

/* USER CODE END Private defines */

#ifdef __cplusplus
}
#endif

#endif /* __MAIN_H */
