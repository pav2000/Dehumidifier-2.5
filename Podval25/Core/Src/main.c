/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.c
  * @brief          : Main program body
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
#include "main.h"
#include "cmsis_os.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include "FreeRTOS.h"
#include "task.h"
#include "app_config.h"
#include "app_diag.h"
#include "control.h"
#include "dwt_delay.h"
#include "flash_settings.h"
#include "tft_screen.h"
#include "network.h"
#include "web_install.h"
#include "../Lib/w5500/dns.h"
#include "../Lib/SpiBus/SpiBus.h"
#include "rtc_time.h"
/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
typedef StaticTask_t osStaticThreadDef_t;
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */
/* CubeMX declares the buffer below. Preserve its stack alignment. */
extern uint32_t updateTftStack[] __attribute__((aligned(8)));
/* Приоритеты задач должны помещаться в таблицу FreeRTOS. */
_Static_assert(osPriorityNormal < osPriorityNormal1 &&
               osPriorityNormal1 < osPriorityNormal2 &&
               osPriorityNormal2 < configMAX_PRIORITIES, "Invalid task priorities");

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/
ADC_HandleTypeDef hadc1;

IWDG_HandleTypeDef hiwdg;

RTC_HandleTypeDef hrtc;

SPI_HandleTypeDef hspi1;
SPI_HandleTypeDef hspi2;
DMA_HandleTypeDef hdma_spi1_rx;
DMA_HandleTypeDef hdma_spi1_tx;

TIM_HandleTypeDef htim3;

UART_HandleTypeDef huart1;

/* Definitions for ReadSensor */
osThreadId_t ReadSensorHandle;
const osThreadAttr_t ReadSensor_attributes = {
  .name = "ReadSensor",
  .stack_size = 174 * 4,
  .priority = (osPriority_t) osPriorityNormal,
};
/* Definitions for UpdateTFT */
osThreadId_t UpdateTFTHandle;
uint32_t updateTftStack[ 175 ];
osStaticThreadDef_t updateTftControlBlock;
const osThreadAttr_t UpdateTFT_attributes = {
  .name = "UpdateTFT",
  .cb_mem = &updateTftControlBlock,
  .cb_size = sizeof(updateTftControlBlock),
  .stack_mem = &updateTftStack[0],
  .stack_size = sizeof(updateTftStack),
  .priority = (osPriority_t) osPriorityNormal2,
};
/* Definitions for WebTask */
osThreadId_t WebTaskHandle;
const osThreadAttr_t WebTask_attributes = {
  .name = "WebTask",
  .stack_size = 352 * 4,
  .priority = (osPriority_t) osPriorityNormal1,
};
/* USER CODE BEGIN PV */
typedef enum { LED_STARTUP, LED_NORMAL, LED_FAULT } LedMode;
static volatile LedMode ledMode = LED_STARTUP;
static volatile bool ledReady;
static volatile bool ledStartupHold = true;
static volatile bool ledPairPulse;
static uint32_t mcuInitStage = APP_DIAG_MCU_HAL;
static bool startupConfigCorrupt;
static uint8_t startupTasks;

/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_DMA_Init(void);
static void MX_ADC1_Init(void);
static void MX_IWDG_Init(void);
static void MX_RTC_Init(void);
static void MX_USART1_UART_Init(void);
static void MX_SPI1_Init(void);
static void MX_SPI2_Init(void);
static void MX_TIM3_Init(void);
void vReadSensor(void *argument);
void vUpdateTFT(void *argument);
void vWebTask(void *argument);

/* USER CODE BEGIN PFP */

/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */
static volatile uint32_t idleCycles; /**< Накопленное время исполнения Idle, такты. */
static volatile uint32_t idleStartedAt; /**< Начало простоя с поправкой на прерывания, такты. */
static volatile bool previousTaskIdle; /**< Текущий интервал принадлежит задаче Idle. */

/**
 * @brief Переносит начало простоя на длительность прерывания.
 * @param start Метка DWT при входе в обработчик.
 */
void AppCpu_IrqEnd(uint32_t start)
{
  /* Вложенное прерывание уже входит во время внешнего обработчика.
     При вытеснении рабочей задачи интервал и так учитывается как занятый. */
  if (previousTaskIdle && (SCB->ICSR & SCB_ICSR_RETTOBASE_Msk))
  {
    idleStartedAt += DWT->CYCCNT - start;
  }
}

/** @brief Завершает текущий интервал при переключении задачи FreeRTOS. */
void AppCpu_OnTaskSwitch(void)
{
  uint32_t now = DWT_Cycles();
  if (previousTaskIdle) { idleCycles += now - idleStartedAt; }
  previousTaskIdle = xTaskGetCurrentTaskHandle() == xTaskGetIdleTaskHandle();
  idleStartedAt = now;
}

static void ReadCpuCounters(uint32_t *total, uint32_t *idle)
{
  /* Снимок делается из задачи TFT, когда предыдущий интервал Idle уже закрыт. */
  taskENTER_CRITICAL();
  *total = DWT_Cycles();
  *idle = idleCycles;
  taskEXIT_CRITICAL();
}

/* Called from the control task. The TIM1 tick reads only the resulting mode. */
static __attribute__((noinline)) LedMode ReadLedMode(void)
{
  AppSelfTestSnapshot snapshot;
  AppSelfTest_Read(&snapshot);
  if (Control_MotorTestActive()) { return LED_STARTUP; }
  bool fault = Control_HasFault();
  for (unsigned i = 0; i < APP_SELFTEST_COUNT; ++i)
  {
    AppSelfTestStatus status = snapshot.stages[i].status;
    if (status < APP_SELFTEST_OK) { return LED_STARTUP; }
    /* The live DHT failure counter also lets the indication recover. */
    if (i != APP_SELFTEST_SENSORS && status == APP_SELFTEST_ERROR) { fault = true; }
  }
  return fault ? LED_FAULT : LED_NORMAL;
}

/* TIM1 supplies a 1 ms tick. TIM3 drives the PWM output independently. */
static void UpdateLeds(void)
{
  static LedMode previous = LED_STARTUP;
  static uint16_t phase;
  static uint8_t pulseMs;
  static bool startupWasHeld = true;
  LedMode mode = ledMode;

  if (!ledStartupHold && startupWasHeld)
  {
    startupWasHeld = false;
    HAL_GPIO_WritePin(LED1_GUESS_GPIO_Port, LED1_GUESS_Pin, GPIO_PIN_SET);
  }
  else if (!ledStartupHold && ledPairPulse)
  {
    ledPairPulse = false;
    pulseMs = 70;
    /* LED1 is active low. */
    HAL_GPIO_WritePin(LED1_GUESS_GPIO_Port, LED1_GUESS_Pin, GPIO_PIN_RESET);
  }
  else if (pulseMs != 0 && --pulseMs == 0)
  {
    HAL_GPIO_WritePin(LED1_GUESS_GPIO_Port, LED1_GUESS_Pin, GPIO_PIN_SET);
  }

  uint32_t fullScale = __HAL_TIM_GET_AUTORELOAD(&htim3) + 1U;
  if (mode != previous)
  {
    phase = 0;
    previous = mode;
    if (mode == LED_STARTUP) { __HAL_TIM_SET_COMPARE(&htim3, TIM_CHANNEL_2, fullScale); }
  }

  if (mode == LED_STARTUP) { return; }

  uint16_t period = mode == LED_FAULT ? 500U : 4000U;
  uint16_t litTime = mode == LED_FAULT ? 250U : period;
  if (phase % 5U == 0)
  {
    uint16_t rampTime = litTime / 2U;
    uint32_t level = phase < litTime ? (phase <= rampTime ? phase : litTime - phase) : 0U;
    __HAL_TIM_SET_COMPARE(&htim3, TIM_CHANNEL_2, fullScale * level / rampTime);
  }
  if (++phase == period) { phase = 0; }
}
#define RTC_DATE_MARKER 0x7C41U

uint16_t AppRtc_ReadSavedDate(void)
{
  return HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR8) == RTC_DATE_MARKER
      ? (uint16_t)HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR7) : 0;
}

void AppRtc_WriteSavedDate(uint16_t packedDate)
{
  bool wasWritable = (PWR->CR & PWR_CR_DBP) != 0;
  HAL_PWR_EnableBkUpAccess();
  HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR8, 0);
  if (packedDate)
  {
    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR7, packedDate);
    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR8, RTC_DATE_MARKER);
  }
  if (!wasWritable) { HAL_PWR_DisableBkUpAccess(); }
}

void AppRuntime_ReadBackup(uint16_t words[5])
{
  for (unsigned i = 0; i < 5; ++i)
  {
    words[i] = (uint16_t)HAL_RTCEx_BKUPRead(&hrtc, RTC_BKP_DR2 + i);
  }
}

void AppRuntime_WriteBackup(const uint16_t words[5])
{
  bool wasWritable = (PWR->CR & PWR_CR_DBP) != 0;
  HAL_PWR_EnableBkUpAccess();
  for (unsigned i = 0; i < 5; ++i)
  {
    HAL_RTCEx_BKUPWrite(&hrtc, RTC_BKP_DR2 + i, words[i]);
  }
  if (!wasWritable) { HAL_PWR_DisableBkUpAccess(); }
}

static void LogTaskCreation(osThreadId_t task, uint32_t id)
{
  AppDiag_Write(APP_DIAG_EVENT_TASK_CREATED, task ? APP_DIAG_OK : APP_DIAG_RTOS_TASK, id);
  if (!task)
  {
    AppSelfTest_Update(APP_SELFTEST_TASKS, APP_SELFTEST_ERROR, APP_DIAG_RTOS_TASK);
    if (id == APP_DIAG_TASK_SENSOR)
    {
      AppSelfTest_Update(APP_SELFTEST_SENSORS, APP_SELFTEST_SKIPPED, APP_DIAG_OK);
      AppSelfTest_Update(APP_SELFTEST_CURRENT, APP_SELFTEST_SKIPPED, APP_DIAG_OK);
    }
    if (id == APP_DIAG_TASK_WEB)
    {
      AppSelfTest_Update(APP_SELFTEST_STORAGE, APP_SELFTEST_SKIPPED, APP_DIAG_OK);
      AppSelfTest_Update(APP_SELFTEST_ETHERNET, APP_SELFTEST_SKIPPED, APP_DIAG_OK);
      AppSelfTest_Update(APP_SELFTEST_IP, APP_SELFTEST_SKIPPED, APP_DIAG_OK);
      AppSelfTest_Update(APP_SELFTEST_CLOCK, APP_SELFTEST_SKIPPED, APP_DIAG_OK);
      AppSelfTest_Update(APP_SELFTEST_NTP, APP_SELFTEST_SKIPPED, APP_DIAG_OK);
    }
  }
}

static void LogTaskStart(uint32_t id)
{
  AppDiag_Write(APP_DIAG_EVENT_TASK_STARTED, APP_DIAG_OK, id);
  const uint8_t allTasks = (1U << APP_DIAG_TASK_SENSOR) |
                          (1U << APP_DIAG_TASK_TFT) |
                          (1U << APP_DIAG_TASK_WEB);
  uint32_t irqState = __get_PRIMASK();
  __disable_irq();
  startupTasks |= (uint8_t)(1U << id);
  bool allStarted = startupTasks == allTasks;
  __set_PRIMASK(irqState);
  if (allStarted) { AppSelfTest_Update(APP_SELFTEST_TASKS, APP_SELFTEST_OK, APP_DIAG_OK); }
}

static void LogMemoryUsage(void)
{
  static size_t lastHeap = SIZE_MAX;
  static uint32_t lastStack[3] = {UINT32_MAX, UINT32_MAX, UINT32_MAX};
  const TaskHandle_t tasks[] = {ReadSensorHandle, UpdateTFTHandle, WebTaskHandle};
  const uint32_t ids[] = {APP_DIAG_TASK_SENSOR, APP_DIAG_TASK_TFT, APP_DIAG_TASK_WEB};
  size_t freeHeap = xPortGetFreeHeapSize();
  if (freeHeap != lastHeap)
  {
    AppDiag_Write(APP_DIAG_EVENT_HEAP_FREE, APP_DIAG_OK, freeHeap);
    lastHeap = freeHeap;
  }
  for (unsigned i = 0; i < sizeof(tasks) / sizeof(tasks[0]); ++i)
  {
    if (tasks[i] == NULL) { continue; }
    uint32_t bytes = uxTaskGetStackHighWaterMark(tasks[i]) * sizeof(StackType_t);
    if (bytes != lastStack[i])
    {
      AppDiag_Write(APP_DIAG_EVENT_STACK_MIN_FREE, APP_DIAG_OK, (ids[i] << 16) | bytes);
      lastStack[i] = bytes;
    }
  }
}

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */
  HAL_StatusTypeDef halStatus;
/* Capture the status of the generated initialization call. */
#define HAL_Init() (halStatus = HAL_Init())

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */
#undef HAL_Init
  AppDiag_Write(APP_DIAG_EVENT_BOOT, APP_DIAG_OK, APP_VERSION);
  AppSelfTest_Update(APP_SELFTEST_MCU, APP_SELFTEST_RUNNING, APP_DIAG_OK);
  uint32_t resetFlags = RCC->CSR &
                (RCC_CSR_PINRSTF | RCC_CSR_PORRSTF | RCC_CSR_SFTRSTF |
                 RCC_CSR_IWDGRSTF | RCC_CSR_WWDGRSTF | RCC_CSR_LPWRRSTF);
  __HAL_RCC_CLEAR_RESET_FLAGS();
  AppDiag_Write(APP_DIAG_EVENT_RESET, APP_DIAG_OK, resetFlags >> RCC_CSR_PINRSTF_Pos);
  if (AppDiag_TakeStackOverflow())
  {
    AppDiag_Write(APP_DIAG_EVENT_STACK_OVERFLOW, APP_DIAG_RTOS_TASK, 0);
  }
  AppDiag_Write(APP_DIAG_EVENT_SELFTEST_START, APP_DIAG_OK, 0);
  if (halStatus != HAL_OK) { Error_Handler(); }
  mcuInitStage = APP_DIAG_MCU_CLOCK;

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */
/* Defer the generated early call until all startup checks have finished. */
#define MX_IWDG_Init() ((void)0)

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_DMA_Init();
  MX_ADC1_Init();
  MX_IWDG_Init();
  MX_RTC_Init();
  MX_USART1_UART_Init();
  MX_SPI1_Init();
  MX_SPI2_Init();
  MX_TIM3_Init();
  /* USER CODE BEGIN 2 */
#undef MX_IWDG_Init
  /* LSI stops on loss of VDD even when VBAT retains the backup registers. */
  AppRtc_RestoreDate((resetFlags & RCC_CSR_PORRSTF) != 0);
  AppDiag_Write(APP_DIAG_EVENT_MCU_INIT, APP_DIAG_OK, APP_DIAG_MCU_DONE);
  mcuInitStage = 0;
  DWT_Init();
  HAL_GPIO_WritePin(LED1_GUESS_GPIO_Port, LED1_GUESS_Pin, GPIO_PIN_RESET);
  __HAL_TIM_SET_COMPARE(&htim3, TIM_CHANNEL_2, __HAL_TIM_GET_AUTORELOAD(&htim3) + 1U);
  if (HAL_TIM_PWM_Start(&htim3, TIM_CHANNEL_2) != HAL_OK) { Error_Handler(); }
  ledReady = true;
  AppSelfTest_Update(APP_SELFTEST_STORAGE, APP_SELFTEST_RUNNING, APP_DIAG_OK);
  bool flashValid = FlashSettings_LoadChecked(&startupConfigCorrupt);
  FlashSettings_RestoreRuntime(flashValid);
  Control_Init();
  Control_WaitForCurrentSensor();
  AppDiag_Write(APP_DIAG_EVENT_FAN_INITIAL, APP_DIAG_OK, FLAG_FAN_CHECK);
  if ((resetFlags & RCC_CSR_PORRSTF) != 0)
  {
    /* LCD_RST удерживается в нуле с MX_GPIO_Init(), пока питание TFT стабилизируется. */
    HAL_Delay(300U);
  }
  TftScreen_Init();
  AppDiag_Write(APP_DIAG_EVENT_TFT_INIT_SENT, APP_DIAG_OK, 0);
  bool startupHasErrors;
  if (!APP_GETBIT(setting.flag, fTFT_OFF))
  {
    TftScreen_UpdateStartup(&startupHasErrors);
  }
  Network_Init();
  /* Capture the status of the generated kernel initialization call. */
  osStatus_t kernelStatus;
#define osKernelInitialize() (kernelStatus = osKernelInitialize())
  /* USER CODE END 2 */

  /* Init scheduler */
  osKernelInitialize();

  /* USER CODE BEGIN RTOS_MUTEX */
#undef osKernelInitialize
  AppDiag_Write(APP_DIAG_EVENT_RTOS, kernelStatus == osOK ? APP_DIAG_OK : APP_DIAG_RTOS_INIT,
                APP_DIAG_RTOS_KERNEL_INIT);
  if (kernelStatus != osOK)
  {
    AppSelfTest_Update(APP_SELFTEST_TASKS, APP_SELFTEST_ERROR, APP_DIAG_RTOS_INIT);
    Error_Handler();
  }
  bool spiReady = spiBusInit();
  AppDiag_Write(APP_DIAG_EVENT_SPI_INIT, spiReady ? APP_DIAG_OK : APP_DIAG_SPI_INIT, 0);
  AppSelfTest_Update(APP_SELFTEST_MCU, spiReady ? APP_SELFTEST_OK : APP_SELFTEST_ERROR,
                     spiReady ? APP_DIAG_OK : APP_DIAG_SPI_INIT);
  if (!spiReady) { Error_Handler(); }
  /* add mutexes, ... */
  if (!AppHistory_Init()) { Error_Handler(); }
  /* USER CODE END RTOS_MUTEX */

  /* USER CODE BEGIN RTOS_SEMAPHORES */
  /* add semaphores, ... */
  /* USER CODE END RTOS_SEMAPHORES */

  /* USER CODE BEGIN RTOS_TIMERS */
  /* start timers, add new ones, ... */
  /* USER CODE END RTOS_TIMERS */

  /* USER CODE BEGIN RTOS_QUEUES */
  bool queueReady = Control_InitCommands();
  AppDiag_Write(APP_DIAG_EVENT_CONTROL_QUEUE, queueReady ? APP_DIAG_OK : APP_DIAG_CTRL_QUEUE, 0);
  if (!queueReady)
  {
    AppSelfTest_Update(APP_SELFTEST_TASKS, APP_SELFTEST_ERROR, APP_DIAG_CTRL_QUEUE);
    Error_Handler();
  }
  /* USER CODE END RTOS_QUEUES */

  /* Create the thread(s) */
  /* creation of ReadSensor */
  ReadSensorHandle = osThreadNew(vReadSensor, NULL, &ReadSensor_attributes);

  /* creation of UpdateTFT */
  UpdateTFTHandle = osThreadNew(vUpdateTFT, NULL, &UpdateTFT_attributes);

  /* creation of WebTask */
  WebTaskHandle = osThreadNew(vWebTask, NULL, &WebTask_attributes);

  /* USER CODE BEGIN RTOS_THREADS */
  LogTaskCreation(ReadSensorHandle, APP_DIAG_TASK_SENSOR);
  LogTaskCreation(UpdateTFTHandle, APP_DIAG_TASK_TFT);
  LogTaskCreation(WebTaskHandle, APP_DIAG_TASK_WEB);
  if (!APP_GETBIT(setting.flag, fTFT_OFF))
  {
    TftScreen_UpdateStartup(&startupHasErrors);
  }
  /* add threads, ... */
  /* USER CODE END RTOS_THREADS */

  /* USER CODE BEGIN RTOS_EVENTS */
  /* Runtime watchdog starts immediately before the scheduler. */
  MX_IWDG_Init();
  mcuInitStage = 0;
  /* add events, ... */
  /* USER CODE END RTOS_EVENTS */

  /* Start scheduler */
  osKernelStart();

  /* We should never get here as control is now taken by the scheduler */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  AppDiag_Write(APP_DIAG_EVENT_RTOS, APP_DIAG_RTOS_INIT, APP_DIAG_RTOS_KERNEL_START);
  AppSelfTest_Update(APP_SELFTEST_TASKS, APP_SELFTEST_ERROR, APP_DIAG_RTOS_INIT);
  while (1)
  {
    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};
  RCC_PeriphCLKInitTypeDef PeriphClkInit = {0};

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_LSI|RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_ON;
  RCC_OscInitStruct.HSEPredivValue = RCC_HSE_PREDIV_DIV1;
  RCC_OscInitStruct.HSIState = RCC_HSI_ON;
  RCC_OscInitStruct.LSIState = RCC_LSI_ON;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLMUL = RCC_PLL_MUL9;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV2;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV1;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_2) != HAL_OK)
  {
    Error_Handler();
  }
  PeriphClkInit.PeriphClockSelection = RCC_PERIPHCLK_RTC|RCC_PERIPHCLK_ADC;
  PeriphClkInit.RTCClockSelection = RCC_RTCCLKSOURCE_LSI;
  PeriphClkInit.AdcClockSelection = RCC_ADCPCLK2_DIV6;
  if (HAL_RCCEx_PeriphCLKConfig(&PeriphClkInit) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief ADC1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_ADC1_Init(void)
{

  /* USER CODE BEGIN ADC1_Init 0 */
  mcuInitStage = APP_DIAG_MCU_ADC;

  /* USER CODE END ADC1_Init 0 */

  ADC_ChannelConfTypeDef sConfig = {0};

  /* USER CODE BEGIN ADC1_Init 1 */

  /* USER CODE END ADC1_Init 1 */

  /** Common config
  */
  hadc1.Instance = ADC1;
  hadc1.Init.ScanConvMode = ADC_SCAN_DISABLE;
  hadc1.Init.ContinuousConvMode = DISABLE;
  hadc1.Init.DiscontinuousConvMode = DISABLE;
  hadc1.Init.ExternalTrigConv = ADC_SOFTWARE_START;
  hadc1.Init.DataAlign = ADC_DATAALIGN_RIGHT;
  hadc1.Init.NbrOfConversion = 1;
  if (HAL_ADC_Init(&hadc1) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Regular Channel
  */
  sConfig.Channel = ADC_CHANNEL_0;
  sConfig.Rank = ADC_REGULAR_RANK_1;
  sConfig.SamplingTime = ADC_SAMPLETIME_239CYCLES_5;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN ADC1_Init 2 */

  /* USER CODE END ADC1_Init 2 */

}

/**
  * @brief IWDG Initialization Function
  * @param None
  * @retval None
  */
static void MX_IWDG_Init(void)
{

  /* USER CODE BEGIN IWDG_Init 0 */
  mcuInitStage = APP_DIAG_MCU_IWDG;

  /* USER CODE END IWDG_Init 0 */

  /* USER CODE BEGIN IWDG_Init 1 */

  /* USER CODE END IWDG_Init 1 */
  hiwdg.Instance = IWDG;
  hiwdg.Init.Prescaler = IWDG_PRESCALER_256;
  hiwdg.Init.Reload = 2500;
  if (HAL_IWDG_Init(&hiwdg) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN IWDG_Init 2 */

  /* USER CODE END IWDG_Init 2 */

}

/**
  * @brief RTC Initialization Function
  * @param None
  * @retval None
  */
static void MX_RTC_Init(void)
{

  /* USER CODE BEGIN RTC_Init 0 */
  mcuInitStage = APP_DIAG_MCU_RTC;

  /* USER CODE END RTC_Init 0 */

  /* USER CODE BEGIN RTC_Init 1 */

  /* USER CODE END RTC_Init 1 */

  /** Initialize RTC Only
  */
  hrtc.Instance = RTC;
  hrtc.Init.AsynchPrediv = RTC_AUTO_1_SECOND;
  hrtc.Init.OutPut = RTC_OUTPUTSOURCE_ALARM;
  if (HAL_RTC_Init(&hrtc) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN RTC_Init 2 */

  /* USER CODE END RTC_Init 2 */

}

/**
  * @brief SPI1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_SPI1_Init(void)
{

  /* USER CODE BEGIN SPI1_Init 0 */
  mcuInitStage = APP_DIAG_MCU_SPI1;

  /* USER CODE END SPI1_Init 0 */

  /* USER CODE BEGIN SPI1_Init 1 */

  /* USER CODE END SPI1_Init 1 */
  /* SPI1 parameter configuration*/
  hspi1.Instance = SPI1;
  hspi1.Init.Mode = SPI_MODE_MASTER;
  hspi1.Init.Direction = SPI_DIRECTION_2LINES;
  hspi1.Init.DataSize = SPI_DATASIZE_8BIT;
  hspi1.Init.CLKPolarity = SPI_POLARITY_LOW;
  hspi1.Init.CLKPhase = SPI_PHASE_1EDGE;
  hspi1.Init.NSS = SPI_NSS_SOFT;
  hspi1.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_4;
  hspi1.Init.FirstBit = SPI_FIRSTBIT_MSB;
  hspi1.Init.TIMode = SPI_TIMODE_DISABLE;
  hspi1.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
  hspi1.Init.CRCPolynomial = 10;
  if (HAL_SPI_Init(&hspi1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN SPI1_Init 2 */

  /* USER CODE END SPI1_Init 2 */

}

/**
  * @brief SPI2 Initialization Function
  * @param None
  * @retval None
  */
static void MX_SPI2_Init(void)
{

  /* USER CODE BEGIN SPI2_Init 0 */
  mcuInitStage = APP_DIAG_MCU_SPI2;

  /* USER CODE END SPI2_Init 0 */

  /* USER CODE BEGIN SPI2_Init 1 */

  /* USER CODE END SPI2_Init 1 */
  /* SPI2 parameter configuration*/
  hspi2.Instance = SPI2;
  hspi2.Init.Mode = SPI_MODE_MASTER;
  hspi2.Init.Direction = SPI_DIRECTION_1LINE;
  hspi2.Init.DataSize = SPI_DATASIZE_8BIT;
  hspi2.Init.CLKPolarity = SPI_POLARITY_HIGH;
  hspi2.Init.CLKPhase = SPI_PHASE_2EDGE;
  hspi2.Init.NSS = SPI_NSS_SOFT;
  hspi2.Init.BaudRatePrescaler = SPI_BAUDRATEPRESCALER_4;
  hspi2.Init.FirstBit = SPI_FIRSTBIT_MSB;
  hspi2.Init.TIMode = SPI_TIMODE_DISABLE;
  hspi2.Init.CRCCalculation = SPI_CRCCALCULATION_DISABLE;
  hspi2.Init.CRCPolynomial = 10;
  if (HAL_SPI_Init(&hspi2) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN SPI2_Init 2 */

  /* USER CODE END SPI2_Init 2 */

}

/**
  * @brief TIM3 Initialization Function
  * @param None
  * @retval None
  */
static void MX_TIM3_Init(void)
{

  /* USER CODE BEGIN TIM3_Init 0 */

  /* USER CODE END TIM3_Init 0 */

  TIM_MasterConfigTypeDef sMasterConfig = {0};
  TIM_OC_InitTypeDef sConfigOC = {0};

  /* USER CODE BEGIN TIM3_Init 1 */

  /* USER CODE END TIM3_Init 1 */
  htim3.Instance = TIM3;
  htim3.Init.Prescaler = 71;
  htim3.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim3.Init.Period = 999;
  htim3.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
  htim3.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_PWM_Init(&htim3) != HAL_OK)
  {
    Error_Handler();
  }
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_RESET;
  sMasterConfig.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim3, &sMasterConfig) != HAL_OK)
  {
    Error_Handler();
  }
  sConfigOC.OCMode = TIM_OCMODE_PWM1;
  sConfigOC.Pulse = 0;
  sConfigOC.OCPolarity = TIM_OCPOLARITY_HIGH;
  sConfigOC.OCFastMode = TIM_OCFAST_DISABLE;
  if (HAL_TIM_PWM_ConfigChannel(&htim3, &sConfigOC, TIM_CHANNEL_2) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN TIM3_Init 2 */

  /* USER CODE END TIM3_Init 2 */
  HAL_TIM_MspPostInit(&htim3);

}

/**
  * @brief USART1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_USART1_UART_Init(void)
{

  /* USER CODE BEGIN USART1_Init 0 */
  mcuInitStage = APP_DIAG_MCU_UART;

  /* USER CODE END USART1_Init 0 */

  /* USER CODE BEGIN USART1_Init 1 */

  /* USER CODE END USART1_Init 1 */
  huart1.Instance = USART1;
  huart1.Init.BaudRate = 115200;
  huart1.Init.WordLength = UART_WORDLENGTH_8B;
  huart1.Init.StopBits = UART_STOPBITS_1;
  huart1.Init.Parity = UART_PARITY_NONE;
  huart1.Init.Mode = UART_MODE_TX_RX;
  huart1.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart1.Init.OverSampling = UART_OVERSAMPLING_16;
  if (HAL_UART_Init(&huart1) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART1_Init 2 */

  /* USER CODE END USART1_Init 2 */

}

/**
  * Enable DMA controller clock
  */
static void MX_DMA_Init(void)
{

  /* DMA controller clock enable */
  __HAL_RCC_DMA1_CLK_ENABLE();

  /* DMA interrupt init */
  /* DMA1_Channel2_IRQn interrupt configuration */
  HAL_NVIC_SetPriority(DMA1_Channel2_IRQn, 5, 0);
  HAL_NVIC_EnableIRQ(DMA1_Channel2_IRQn);
  /* DMA1_Channel3_IRQn interrupt configuration */
  HAL_NVIC_SetPriority(DMA1_Channel3_IRQn, 5, 0);
  HAL_NVIC_EnableIRQ(DMA1_Channel3_IRQn);

}

/**
  * @brief GPIO Initialization Function
  * @param None
  * @retval None
  */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  /* USER CODE BEGIN MX_GPIO_Init_1 */

  /* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOD_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOA, W25Q_CS_Pin|W5500_CS_Pin|LED1_GUESS_Pin, GPIO_PIN_SET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOA, RELAY2_HEAT_GUESS_Pin|RELAY1_FAN_GUESS_Pin|LCD_RST_Pin|CS_SDCARD_GUESS_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOB, W5500_RST_Pin|LCD_RS_Pin|BEEP_GUESS_Pin|DHT_IN_bitbang_Pin
                          |DHT_OUT_bitbang_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(LCD_CS_GPIO_Port, LCD_CS_Pin, GPIO_PIN_SET);

  /*Configure GPIO pin : PC13 */
  GPIO_InitStruct.Pin = GPIO_PIN_13;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOC, &GPIO_InitStruct);

  /*Configure GPIO pins : W25Q_CS_Pin RELAY2_HEAT_GUESS_Pin RELAY1_FAN_GUESS_Pin W5500_CS_Pin
                           LCD_RST_Pin CS_SDCARD_GUESS_Pin LED1_GUESS_Pin */
  GPIO_InitStruct.Pin = W25Q_CS_Pin|RELAY2_HEAT_GUESS_Pin|RELAY1_FAN_GUESS_Pin|W5500_CS_Pin
                          |LCD_RST_Pin|CS_SDCARD_GUESS_Pin|LED1_GUESS_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOA, &GPIO_InitStruct);

  /*Configure GPIO pins : W5500_RST_Pin LCD_RS_Pin LCD_CS_Pin BEEP_GUESS_Pin
                           DHT_IN_bitbang_Pin DHT_OUT_bitbang_Pin */
  GPIO_InitStruct.Pin = W5500_RST_Pin|LCD_RS_Pin|LCD_CS_Pin|BEEP_GUESS_Pin
                          |DHT_IN_bitbang_Pin|DHT_OUT_bitbang_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /*Configure GPIO pin : PB14 */
  GPIO_InitStruct.Pin = GPIO_PIN_14;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /*Configure GPIO pin : KEY_GUESS_Pin */
  GPIO_InitStruct.Pin = KEY_GUESS_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(KEY_GUESS_GPIO_Port, &GPIO_InitStruct);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */

/* USER CODE END 4 */

/* USER CODE BEGIN Header_vReadSensor */
/**
  * @brief  Function implementing the ReadSensor thread.
  * @param  argument: Not used
  * @retval None
  */
/* USER CODE END Header_vReadSensor */
void vReadSensor(void *argument)
{
  /* USER CODE BEGIN 5 */
  LogTaskStart(APP_DIAG_TASK_SENSOR);
  const uint32_t startupDhtMs = 2000U;
  uint32_t startupCurrentMs = 4000U;
  bool currentRetryAllowed = true;
  uint32_t dhtTick = 0;
  bool currentStartupDone = false;
  bool dhtStartupDone = false;
  bool dhtRetry = false;
  uint32_t testTick = 0;
  uint32_t curTick;
  uint32_t memoryTick = 0;
  bool memoryLogged = false;

  for (;;)
  {
    if (!currentStartupDone && HAL_GetTick() >= startupCurrentMs)
    {
      currentStartupDone = Control_TestCurrentSensor(currentRetryAllowed);
      if (!currentStartupDone)
      {
        currentRetryAllowed = false;
        startupCurrentMs = HAL_GetTick() + 2000U;
      }
    }
    Control_ApplyCommands();
    Control_PollVentilationTimer();
    bool pairRead = false;
    if (!Control_PollMotorTest())
    {
      if (currentStartupDone) { Control_UpdateCurrent(); }
      Control_UpdateRuntime();

      curTick = osKernelGetTickCount();
      const uint32_t dhtInterval = APP_TIME_SCAN_SENSOR < 2000U ? 2000U : APP_TIME_SCAN_SENSOR;
      if (!dhtStartupDone && (dhtRetry ? curTick - dhtTick >= startupDhtMs
                                         : HAL_GetTick() >= startupDhtMs))
      {
        pairRead = Control_TestSensors(dhtRetry);
        dhtStartupDone = pairRead || dhtRetry;
        dhtRetry = !dhtStartupDone;
        dhtTick = osKernelGetTickCount();
      }
      else if (dhtStartupDone && curTick - dhtTick >= dhtInterval)
      {
        pairRead = Control_Measurement();
        dhtTick = osKernelGetTickCount();
      }
      AppHistory_Update(osKernelGetTickCount());
      if (curTick - testTick > 24UL * APP_TIME_HOUR)
      {
        testTick = curTick;
        if (APP_GETBIT(setting.flag, fTEST)) { Control_StartMotorTest(); }
      }
    }
    AppState_PublishStatus();
    LedMode mode = ReadLedMode();
    uint32_t irqState = __get_PRIMASK();
    __disable_irq();
    ledMode = mode;
    if (!ledStartupHold && pairRead) { ledPairPulse = true; }
    if (mode != LED_STARTUP && APP_GETBIT(setting.flag, fTFT_OFF)) { ledStartupHold = false; }
    __set_PRIMASK(irqState);

    curTick = osKernelGetTickCount();
    if (!memoryLogged || curTick - memoryTick >= 30U * osKernelGetTickFreq())
    {
      LogMemoryUsage();
      memoryTick = curTick;
      memoryLogged = true;
    }
    /* Only a completed control iteration can extend the watchdog window. */
    HAL_IWDG_Refresh(&hiwdg);
    uint32_t delay = 500U;
    if (!dhtStartupDone)
    {
      uint32_t elapsed = dhtRetry ? curTick - dhtTick : HAL_GetTick();
      if (elapsed < startupDhtMs && startupDhtMs - elapsed < delay)
      {
        delay = startupDhtMs - elapsed;
      }
    }
    if (!currentStartupDone)
    {
      uint32_t elapsed = HAL_GetTick();
      if (elapsed < startupCurrentMs && startupCurrentMs - elapsed < delay)
      {
        delay = startupCurrentMs - elapsed;
      }
    }
    osDelay(delay);
  }
  /* USER CODE END 5 */
}

/* USER CODE BEGIN Header_vUpdateTFT */
/**
* @brief Function implementing the UpdateTFT thread.
* @param argument: Not used
* @retval None
*/
static void ShowStartupResults(void)
{
  bool hasErrors;
  const uint32_t ticksPerSecond = osKernelGetTickFreq();
  const uint32_t refreshTicks = (ticksPerSecond + 9U) / 10U;

  while (!TftScreen_UpdateStartup(&hasErrors))
  {
    osDelay(refreshTicks);
  }

  /* The first tick may arrive immediately after the final frame is drawn. */
  const uint32_t holdSeconds = hasErrors ? 5U : 1U;
  osDelay(holdSeconds * ticksPerSecond + 1U);
}
/* USER CODE END Header_vUpdateTFT */
void vUpdateTFT(void *argument)
{
  /* USER CODE BEGIN vUpdateTFT */
  LogTaskStart(APP_DIAG_TASK_TFT);
  if (!APP_GETBIT(setting.flag, fTFT_OFF))
  {
    ShowStartupResults();
  }
  uint32_t updateHourTick = 0;
  uint8_t ip[4];
  bool mainScreenLogged = false;
  uint32_t cpuSampleTick = osKernelGetTickCount();
  const uint32_t cpuSamplePeriod = 2U * osKernelGetTickFreq();
  uint32_t previousTotalCycles, previousIdleCycles;
  uint32_t windowTotalCycles = 0, windowIdleCycles = 0;
  ReadCpuCounters(&previousTotalCycles, &previousIdleCycles);

  for (;;)
  {
    uint32_t curTick = osKernelGetTickCount();

    AppStatus status;
    AppState_ReadStatus(&status);
    if (curTick - cpuSampleTick >= cpuSamplePeriod)
    {
      uint32_t total, idle;
      ReadCpuCounters(&total, &idle);
      windowTotalCycles = total - previousTotalCycles;
      windowIdleCycles = idle - previousIdleCycles;
      if (windowTotalCycles && windowIdleCycles <= windowTotalCycles)
      {
        appCpuPermille = (uint16_t)(((uint64_t)(windowTotalCycles - windowIdleCycles) * 1000U
                                     + windowTotalCycles / 2U) / windowTotalCycles);
      }
      previousTotalCycles = total;
      previousIdleCycles = idle;
      cpuSampleTick = curTick;
    }
    if (!APP_GETBIT(status.configFlags, fTFT_OFF) &&
        curTick - updateHourTick > 60UL * 60UL * 1000UL)
    {
      updateHourTick = curTick;
      if (APP_GETBIT(status.configFlags, fTFT_RST)) { TftScreen_Init(); }
    }

    Network_GetLocalIp(ip);
    bool historyUpdated = TftScreen_Update(&status, ip, NetworkMac);
    TftScreen_UpdateCpuLoad(windowTotalCycles, windowIdleCycles);
    if (!mainScreenLogged && !APP_GETBIT(status.configFlags, fTFT_OFF))
    {
      AppDiag_Write(APP_DIAG_EVENT_SCREEN_MAIN, APP_DIAG_OK, 0);
      ledStartupHold = false;
      mainScreenLogged = true;
    }
    if (historyUpdated && APP_GETBIT(status.configFlags, fBEEP))
    {
      Control_Beep(30);
    }

    osDelay(APP_TIME_UPDATE_TFT);
  }
  /* USER CODE END vUpdateTFT */
}

/* USER CODE BEGIN Header_vWebTask */
static AppDiagCode PublishClockStatus(void)
{
  struct tm clock = {0};
  bool readable = AppRtc_GetTime(&clock);
  bool valid = readable && AppRtc_IsTimeValid(&clock);
  AppState_SetNetworkStatus(Network_CheckLink(), readable, valid,
                            (uint8_t)clock.tm_hour, (uint8_t)clock.tm_min);
  return valid ? APP_DIAG_OK : (readable ? APP_DIAG_RTC_UNSET : APP_DIAG_RTC_IO);
}

static void FinishRtcStartup(const struct tm *first, bool firstReadable, uint32_t started)
{
  struct tm last;
  bool readable = AppRtc_GetTime(&last);
  uint32_t elapsed = HAL_GetTick() - started;
  AppDiagCode code = APP_DIAG_RTC_IO;
  AppSelfTestStatus status = APP_SELFTEST_ERROR;
  if (firstReadable && readable)
  {
    int32_t advance = AppRtc_ElapsedSeconds(first, &last);
    uint32_t expected = (elapsed + 500U) / 1000U;
    if (advance == 0) { code = APP_DIAG_RTC_STOPPED; }
    else if (advance < 0 || (uint32_t)advance + 1U < expected ||
             (uint32_t)advance > expected + 1U)
    {
      code = APP_DIAG_RTC_STEP;
    }
    else if (!AppRtc_IsTimeValid(&last))
    {
      code = APP_DIAG_RTC_UNSET;
      status = APP_SELFTEST_WARNING;
    }
    else
    {
      code = APP_DIAG_OK;
      status = APP_SELFTEST_OK;
    }
    uint32_t loggedAdvance = advance < 0 || advance >= UINT16_MAX ? UINT16_MAX : (uint32_t)advance;
    AppDiag_Write(APP_DIAG_EVENT_RTC_PROGRESS, code, (elapsed << 16) | loggedAdvance);
  }
  AppSelfTest_Update(APP_SELFTEST_CLOCK, status, code);
}

/**
* @brief Function implementing the WebTask thread.
* @param argument: Not used
* @retval None
*/
/* USER CODE END Header_vWebTask */
void vWebTask(void *argument)
{
  /* USER CODE BEGIN vWebTask */
  LogTaskStart(APP_DIAG_TASK_WEB);
  AppDiagCode storageCode = WebInstall_CheckStartup();
  if (startupConfigCorrupt) { storageCode = APP_DIAG_CFG_INVALID; }
  AppSelfTest_Update(APP_SELFTEST_STORAGE,
                     storageCode == APP_DIAG_OK ? APP_SELFTEST_OK : APP_SELFTEST_ERROR,
                     storageCode);

  AppSelfTest_Update(APP_SELFTEST_CLOCK, APP_SELFTEST_RUNNING, APP_DIAG_OK);
  struct tm first;
  bool firstReadable = AppRtc_GetTime(&first);
  uint32_t rtcStarted = HAL_GetTick();
  bool rtcPending = true;
  for (;;)
  {
    if (rtcPending && HAL_GetTick() - rtcStarted >= 2000U)
    {
      FinishRtcStartup(&first, firstReadable, rtcStarted);
      rtcPending = false;
    }
    if (!rtcPending && !Network_InitialAddressPending()) { break; }
    Network_CheckLink();
    /* При передаче файла опрашиваем SENDOK на каждом такте RTOS. */
    osDelay(Network_WebServerPoll() ? 1U : 5U);
  }

  AppDiagCode ntpCode;
  if (APP_GETBIT(setting.flag, fNTP))
  {
    AppSelfTest_Update(APP_SELFTEST_NTP, APP_SELFTEST_RUNNING, APP_DIAG_OK);
    if (!Network_PollNtp(&ntpCode)) { ntpCode = APP_DIAG_LINK_DOWN; }
    AppSelfTest_Update(APP_SELFTEST_NTP,
                       ntpCode == APP_DIAG_OK ? APP_SELFTEST_OK : APP_SELFTEST_WARNING, ntpCode);
  }
  else { AppSelfTest_Update(APP_SELFTEST_NTP, APP_SELFTEST_SKIPPED, APP_DIAG_OK); }
  AppDiagCode rtcCode = PublishClockStatus();
  AppDiag_Write(APP_DIAG_EVENT_RTC_READ, rtcCode, 0);
  uint32_t netTick = osKernelGetTickCount();

  for (;;)
  {
    bool attemptedSync = Network_PollNtp(&ntpCode);
    uint32_t curTick = osKernelGetTickCount();
    if (attemptedSync || curTick - netTick >= APP_TIME_UPDATE_TFT)
    {
      netTick = curTick;
      if (FLAG_NET_CHECK) { FLAG_NET_TRUE; } else { FLAG_NET_FALSE; }
      static AppDiagObservation clockDiag;
      AppDiag_Observe(&clockDiag, APP_DIAG_EVENT_RTC_READ, PublishClockStatus(), 0);
    }
    /* При передаче файла опрашиваем SENDOK на каждом такте RTOS. */
    osDelay(Network_WebServerPoll() ? 1U : 5U);
  }
  /* USER CODE END vWebTask */
}

/**
  * @brief  Period elapsed callback in non blocking mode
  * @note   This function is called  when TIM1 interrupt took place, inside
  * HAL_TIM_IRQHandler(). It makes a direct call to HAL_IncTick() to increment
  * a global variable "uwTick" used as application time base.
  * @param  htim : TIM handle
  * @retval None
  */
void HAL_TIM_PeriodElapsedCallback(TIM_HandleTypeDef *htim)
{
  /* USER CODE BEGIN Callback 0 */

  /* USER CODE END Callback 0 */
  if (htim->Instance == TIM1)
  {
    HAL_IncTick();
  }
  /* USER CODE BEGIN Callback 1 */
  static uint32_t dnsSecondTick;
  if (htim->Instance == TIM1)
  {
    uint32_t now = HAL_GetTick();
    if (ledReady) { UpdateLeds(); }
    if (now - dnsSecondTick >= 1000U)
    {
      dnsSecondTick = now;
      DNS_time_handler();
    }
  }

  /* USER CODE END Callback 1 */
}

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  if (mcuInitStage)
  {
    AppSelfTest_Update(APP_SELFTEST_MCU, APP_SELFTEST_ERROR, APP_DIAG_INIT_FAIL);
    AppDiag_Write(APP_DIAG_EVENT_MCU_INIT, APP_DIAG_INIT_FAIL, mcuInitStage);
  }
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
