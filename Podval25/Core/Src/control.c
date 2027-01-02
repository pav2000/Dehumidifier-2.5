/*
 * Copyright (c) 2016-2026 by Pavel Panfilov <firstlast2007@gmail.com>  telegram @pav20000
 * "Осушитель 2.5" устройство для осушения (уменьшения) влажности помещений.
 * This file is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public
 * License as published by the Free Software Foundation; either
 * version 3.0 of the License, or (at your option) any later version.
 *
 * This file is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.See the
 * GNU General Public License for more details.
 */

/** Управляет реле, опрашивает датчики и обрабатывает команды управления. */

#include "control.h"
#include "control_policy.h"
#include "app_diag.h"
#include "main.h"
#include "dwt_delay.h"
#include "../Lib/DHT22/dht22.h"
#include "cmsis_os2.h"
#include "FreeRTOS.h"
#include <math.h>
#include <string.h>

extern ADC_HandleTypeDef  hadc1; /**< Дескриптор АЦП канала датчика тока. */

#define ADC_POLL_TIMEOUT_MS  1U
#define CONTROL_QUEUE_DEPTH 2U

static osMessageQueueId_t s_commands; /**< Дескриптор очереди команд управления. */
static StaticQueue_t s_commandQueue; /**< Память управляющей структуры статической очереди. */
static ControlCommand s_commandStorage[CONTROL_QUEUE_DEPTH]; /**< Хранилище команд статической очереди. */
static uint32_t s_saveRevision; /**< Версия настроек для согласования сохранения. */
static bool s_resetPending; /**< Признак ожидающего запроса сброса. */
static volatile bool s_rebootRequested; /**< Признак запроса перезагрузки после сохранения. */
static volatile uint8_t s_settingsCommandsPending; /**< Число ожидающих команд изменения настроек. */
/** Фазы проверки двигателя. */
static enum { MOTOR_TEST_IDLE, /**< Проверка не активна. */ MOTOR_TEST_STARTING, /**< Ожидание запуска двигателя. */ MOTOR_TEST_FINISHING /**< Завершение проверки двигателя. */ } s_motorTestPhase; /**< Текущая фаза проверки двигателя. */
static bool s_motorWasOn; /**< Состояние вентилятора до проверки. */
static uint32_t s_motorTestPhaseTick; /**< Метка начала фазы проверки, мс. */
enum { FAN_SERVICE_DURATION_MS = 4000U };
static volatile FanServiceStatus s_fanServiceStatus;
static volatile uint16_t s_fanServiceCurrent;
static void StartFanServiceTest(void);
static volatile CurrentCalibrationStatus s_currentCalibrationStatus;
static volatile uint16_t s_currentCalibrationOffset;
static void RunCurrentCalibration(void);
/**
 * @brief Пересчитывает усреднённые показания обоих датчиков.
 */
static void RecalculateAverages(void);
static bool s_adcCalibrated; /**< Результат калибровки ADC1. */
static uint32_t s_fanStartTick; /**< Время включения реле для выдержки перед проверкой, мс. */
static bool s_rmsStarted; /**< Успешный запуск ADC2. */
static volatile bool s_startupCurrentPending;
/**
 * @brief Учитывает время работы блока и исполнительных устройств.
 */
static void AccountRuntime(void);

/**
 * @brief Останавливает исполнительные устройства при выключении режима.
 */
static void StopForBlockOff(void)
{
    sensors.fanReason = FAN_DISABLED;
    s_motorTestPhase = MOTOR_TEST_IDLE;
    if (s_fanServiceStatus == FAN_SERVICE_RUNNING) { s_fanServiceStatus = FAN_SERVICE_CANCELLED; }
    if (FLAG_FAN_CHECK) { Control_FanOff(); }
#ifdef APP_USE_HEAT
    if (FLAG_HEAT_CHECK) { Control_HeatOff(); }
#endif
}

/**
 * @brief Создаёт очередь команд управления.
 * @return true при успешной инициализации.
 */
bool Control_InitCommands(void)
{
    const osMessageQueueAttr_t attributes = {
        .cb_mem = &s_commandQueue, .cb_size = sizeof(s_commandQueue),
        .mq_mem = s_commandStorage, .mq_size = sizeof(s_commandStorage)
    };
    s_saveRevision = 0;
    s_resetPending = false;
    s_rebootRequested = false;
    s_settingsCommandsPending = 0;
    s_fanServiceStatus = FAN_SERVICE_IDLE;
    s_fanServiceCurrent = 0;
    s_commands = osMessageQueueNew(CONTROL_QUEUE_DEPTH, sizeof(ControlCommand), &attributes);
    return s_commands != NULL;
}

/**
 * @brief Передаёт команду в очередь управления.
 * @param command Команда изменения настроек.
 * @return true при постановке в очередь.
 */
bool Control_QueueCommand(const ControlCommand *command)
{
    if (s_commands == NULL) { return false; }
    bool save = (command->fields & CONTROL_SAVE_SETTINGS) != 0;
    bool testFan = command->fields == CONTROL_TEST_FAN;
    bool calibrate = command->fields == CONTROL_CALIBRATE_CURRENT;
    uint32_t irqState = __get_PRIMASK();
    __disable_irq();
    /* Изменения блокируются на время подготовки перезагрузки. */
    if (s_rebootRequested || (calibrate && s_currentCalibrationStatus == CURRENT_CAL_PENDING) || (testFan &&
        (s_startupCurrentPending || s_fanServiceStatus == FAN_SERVICE_QUEUED || Control_MotorTestActive())))
    {
        __set_PRIMASK(irqState);
        return false;
    }
    FanServiceStatus previousTest = s_fanServiceStatus;
    CurrentCalibrationStatus previousCalibration = s_currentCalibrationStatus;
    if (testFan) { s_fanServiceStatus = FAN_SERVICE_QUEUED; }
    if (calibrate) { s_currentCalibrationStatus = CURRENT_CAL_PENDING; }
    if (save) { ++s_settingsCommandsPending; }
    if (command->reset) { s_rebootRequested = true; }
    __set_PRIMASK(irqState);

    /* При отказе очереди нужно откатить предварительные флаги запроса. */
    if (osMessageQueuePut(s_commands, command, 0, 0) == osOK) { return true; }
    irqState = __get_PRIMASK();
    __disable_irq();
    if (testFan) { s_fanServiceStatus = previousTest; }
    if (calibrate) { s_currentCalibrationStatus = previousCalibration; }
    if (save) { --s_settingsCommandsPending; }
    if (command->reset) { s_rebootRequested = false; }
    __set_PRIMASK(irqState);
    return false;
}

/**
 * @brief Проверяет наличие команд изменения настроек.
 * @return true, если команды ожидают обработки.
 */
bool Control_SettingsCommandPending(void)
{
    return s_settingsCommandsPending != 0;
}

/**
 * @brief Проверяет запрос перезагрузки.
 * @return true при наличии запроса.
 */
bool Control_RebootRequested(void) { return s_rebootRequested; }

/**
 * @brief Отменяет ожидающую перезагрузку.
 */
void Control_CancelPendingReset(void)
{
    uint32_t irqState = __get_PRIMASK();
    __disable_irq();
    s_resetPending = false;
    s_rebootRequested = false;
    __set_PRIMASK(irqState);
}

/**
 * @brief Применяет ожидающие команды к настройкам устройства.
 */
static volatile uint32_t s_ventilationDeadline;
static volatile bool s_ventilationActive;
static bool VentilationAllowed(void);
static void FinishVentilation(void);

void Control_ApplyCommands(void)
{
    ControlCommand command;
    if (s_commands == NULL || s_resetPending ||
        osMessageQueueGet(s_commands, &command, NULL, 0) != osOK) { return; }
    if (command.fields == CONTROL_VENTILATION_TIMER)
    {
        unsigned minutes = command.ventilationMinutes;
        if (!minutes)
        {
            if (s_ventilationActive)
            {
                FinishVentilation();
            }
        }
        else if ((minutes == 15U || minutes == 30U || minutes == 60U) && VentilationAllowed() &&
                 !Control_MotorTestActive() && s_fanServiceStatus != FAN_SERVICE_QUEUED)
        {
            s_ventilationDeadline = HAL_GetTick() + minutes * 60000U;
            s_ventilationActive = true;
            Control_CheckOn();
        }
        return;
    }
    if (command.fields == CONTROL_TEST_FAN)
    {
        StartFanServiceTest();
        return;
    }
    if (command.fields == CONTROL_CALIBRATE_CURRENT)
    {
        RunCurrentCalibration();
        return;
    }

    uint32_t irqState = __get_PRIMASK();
    __disable_irq();
    type_setting_eeprom before;
    memcpy(&before, &setting, sizeof(before));
    if (command.fields & CONTROL_SET_MODE) { Control_SetMode((TYPE_MODE)command.mode); }
    if (command.fields & CONTROL_SET_IP) { memcpy(setting.ip, command.ip, sizeof(setting.ip)); }
    if (command.fields & CONTROL_SET_DNS) { memcpy(setting.dns, command.dns, sizeof(setting.dns)); }
    if (command.fields & CONTROL_SET_GATEWAY) { memcpy(setting.gateway, command.gateway, sizeof(setting.gateway)); }
    if (command.fields & CONTROL_SET_MASK) { memcpy(setting.mask, command.mask, sizeof(setting.mask)); }
    if (command.fields & CONTROL_SET_NTP_SERVER) { memcpy(setting.ntpServer, command.ntpServer, sizeof(setting.ntpServer)); }
    if (command.fields & CONTROL_SET_TIMEZONE) { setting.timezoneMinutes = command.timezoneMinutes; }
    if (command.fields & CONTROL_SET_OFFSET) { setting.constACS758 = command.offset; }
    if (command.fields & CONTROL_SET_MIN_CURRENT) { setting.CurMin = command.minCurrent; }
    if (command.fields & CONTROL_SET_TEMP_IN) { setting.eTIN = command.tempIn; }
    if (command.fields & CONTROL_SET_TEMP_OUT) { setting.eTOUT = command.tempOut; }
    if (command.fields & CONTROL_SET_HUM_IN) { setting.eHIN = command.humIn; }
    if (command.fields & CONTROL_SET_HUM_OUT) { setting.eHOUT = command.humOut; }
    if ((command.fields & CONTROL_SET_AVERAGE_WINDOW) &&
        command.averageWindow >= APP_AVERAGE_MIN && command.averageWindow <= APP_AVERAGE_MAX)
    {
        setting.averageWindow = command.averageWindow;
    }
    setting.flag = (uint16_t)((setting.flag & ~command.flagMask) | (command.flags & command.flagMask));
    bool changed = memcmp(&before, &setting, sizeof(setting)) != 0;
    bool save = (command.fields & CONTROL_SAVE_SETTINGS) != 0;
    if (before.constACS758 != setting.constACS758 || ((before.flag ^ setting.flag) & (1U << fAUTO)))
    {
        uint32_t manual = setting.constACS758 * 10U;
        sensors.offsetACS758 = APP_GETBIT(setting.flag, fAUTO)
            ? sensors.autoACS758 : (manual > UINT16_MAX ? UINT16_MAX : (uint16_t)manual);
        sensors.currentValid = false;
    }
    if (changed || save || command.reset) { ++s_saveRevision; }
    if (save) { --s_settingsCommandsPending; }
    s_resetPending = command.reset;
    __set_PRIMASK(irqState);
    if (setting.mode == BLOCK_OFF &&
        (s_fanServiceStatus != FAN_SERVICE_RUNNING || (command.fields & CONTROL_SET_MODE)))
    {
        StopForBlockOff();
    }
    if (before.averageWindow != setting.averageWindow ||
        before.eTIN != setting.eTIN || before.eTOUT != setting.eTOUT ||
        before.eHIN != setting.eHIN || before.eHOUT != setting.eHOUT)
    {
        RecalculateAverages();
    }
    AppState_PublishStatus();
}

/**
 * @brief Копирует настройки для сохранения и их версию.
 * @param revision Версия данных для согласованного чтения или сохранения.
 * @param config Выход для копии настроек.
 * @param reset Выход для признака перезагрузки.
 * @return true, если требуется сохранение.
 */
bool Control_CopyPendingSave(uint32_t *revision, type_setting_eeprom *config, bool *reset)
{
    uint32_t irqState = __get_PRIMASK();
    __disable_irq();
    bool changed = *revision != s_saveRevision;
    *revision = s_saveRevision;
    *reset = s_resetPending;
    if (changed && config != NULL)
    {
        if (*reset) { AccountRuntime(); }
        memcpy(config, &setting, sizeof(*config));
    }
    __set_PRIMASK(irqState);
    return changed;
}

static DHT22_Handle s_dhtIn; /**< Дескриптор внутреннего датчика DHT22. */
static DHT22_Handle s_dhtOut; /**< Дескриптор наружного датчика DHT22. */

/** Один замер датчика DHT22. */
typedef struct
{
    int16_t temperature, /**< Температура, 0,01 °C. */ humidity; /**< Относительная влажность, 0,01 %. */
} DhtSample;

/** Окно корректных замеров датчика. */
typedef struct
{
    DhtSample samples[APP_AVERAGE_MAX]; /**< Буфер корректных замеров датчика. */
    unsigned next, /**< Индекс следующего элемента. */ count; /**< Число действительных элементов. */
    uint32_t lastSuccess;
} DhtWindow;

static DhtWindow s_inWindow; /**< Окно корректных замеров внутреннего датчика. */
static DhtWindow s_outWindow; /**< Окно корректных замеров наружного датчика. */
enum { DHT_FAN_STOP_FAILURES = 5 };
static uint8_t s_dhtFailedPolls; /**< Число неудачных опросов пары подряд. */
static AppDiagObservation s_dhtInDiag, s_dhtOutDiag; /**< Состояние регистрации ошибок внутреннего датчика. Состояние регистрации ошибок наружного датчика. */

static uint32_t s_runtimeTick; /**< Метка последнего учёта наработки, мс. */
static uint32_t s_unitRemainder; /**< Неучтённое время работы блока, мс. */
static uint32_t s_motorRemainder; /**< Неучтённое время работы двигателя, мс. */
#ifdef APP_USE_HEAT
static uint32_t s_heatRemainder; /**< Неучтённое время работы нагревателя, мс. */
#endif

/**
 * @brief Устанавливает допустимый режим управления.
 * @param mode Режим работы устройства.
 */
void Control_SetMode(TYPE_MODE mode)
{
    mode = ControlPolicy_NormalizeMode(mode);
    if (mode != setting.mode) { sensors.fanReason = FAN_WAIT; }
    setting.mode = mode;
}

/**
 * @brief Переводит накопленное время в единицы счётчика наработки.
 * @param elapsed Прошедшее время, мс.
 * @param remainder Указатель на счётчик или остаток времени.
 * @param counter Указатель на счётчик или остаток времени.
 */
static void AddRuntime(uint32_t elapsed, uint32_t *remainder, uint32_t *counter)
{

    *counter += elapsed / APP_TIME_SCAN_SENSOR;
    *remainder += elapsed % APP_TIME_SCAN_SENSOR;
    if (*remainder >= APP_TIME_SCAN_SENSOR)
    {
        *remainder -= APP_TIME_SCAN_SENSOR;
        ++*counter;
    }
}

/**
 * @brief Учитывает время работы блока и исполнительных устройств.
 */
static void AccountRuntime(void)
{
    uint32_t now = HAL_GetTick();
    uint32_t elapsed = now - s_runtimeTick;
    s_runtimeTick = now;
    AddRuntime(elapsed, &s_unitRemainder, &setting.hour_unit);
    if (FLAG_FAN_CHECK)
    {
        AddRuntime(elapsed, &s_motorRemainder, &setting.hour_motor);
    }
#ifdef APP_USE_HEAT
    if (FLAG_HEAT_CHECK)
    {
        AddRuntime(elapsed, &s_heatRemainder, &setting.hour_heat);
    }
#endif
}

/**
 * @brief Обновляет счётчики наработки.
 */
void Control_UpdateRuntime(void)
{
    uint32_t irqState = __get_PRIMASK();
    __disable_irq();
    AccountRuntime();
    __set_PRIMASK(irqState);
}

/**
 * @brief Настраивает безопасные состояния выходов и калибрует АЦП.
 */
void Control_Init(void)
{
    s_motorTestPhase = MOTOR_TEST_IDLE;
    s_startupCurrentPending = false;
    Control_SetMode(setting.mode);

    HAL_StatusTypeDef adcStatus = HAL_ADCEx_Calibration_Start(&hadc1);
    s_adcCalibrated = adcStatus == HAL_OK;
    s_rmsStarted = AcsStart();
    sensors.currentValid = false;
    sensors.autoOffsetValid = false;
    if (!s_adcCalibrated)
    {
        AppDiag_Write(APP_DIAG_EVENT_ADC_CALIBRATION, APP_DIAG_ADC_HW_CALIBRATION, (uint32_t)adcStatus);
    }

    HAL_GPIO_WritePin(RELAY1_FAN_GUESS_GPIO_Port, RELAY1_FAN_GUESS_Pin, GPIO_PIN_RESET);
#ifdef APP_USE_HEAT
    HAL_GPIO_WritePin(RELAY2_HEAT_GUESS_GPIO_Port, RELAY2_HEAT_GUESS_Pin, GPIO_PIN_RESET);
#endif
    HAL_GPIO_WritePin(BEEP_GUESS_GPIO_Port, BEEP_GUESS_Pin, GPIO_PIN_RESET);

    FLAG_FAN_OFF;
#ifdef APP_USE_HEAT
    FLAG_HEAT_OFF;
#endif
    FLAG_TEST_OK;
    FLAG_NTP_ERR;

    DHT22_Init(&s_dhtIn,  DHT_IN_bitbang_GPIO_Port,  DHT_IN_bitbang_Pin);
    DHT22_Init(&s_dhtOut, DHT_OUT_bitbang_GPIO_Port, DHT_OUT_bitbang_Pin);
    s_inWindow = (DhtWindow){0};
    s_outWindow = (DhtWindow){0};
    s_dhtFailedPolls = 0;
    s_dhtInDiag = (AppDiagObservation){0};
    s_dhtOutDiag = (AppDiagObservation){0};
    s_runtimeTick = HAL_GetTick();
    s_unitRemainder = 0;
    s_motorRemainder = 0;
#ifdef APP_USE_HEAT
    s_heatRemainder = 0;
#endif
    AppState_PublishStatus();
}

/**
 * @brief Включает реле вентилятора и обновляет флаг состояния.
 */
void Control_FanOn(void)
{
    uint32_t irqState = __get_PRIMASK();
    __disable_irq();
    AccountRuntime();
    bool changed = !FLAG_FAN_CHECK;
    HAL_GPIO_WritePin(RELAY1_FAN_GUESS_GPIO_Port, RELAY1_FAN_GUESS_Pin, GPIO_PIN_SET);
    FLAG_FAN_ON;
    if (changed) s_fanStartTick = HAL_GetTick();
    AppHistory_MarkFanRun();
    if (changed) { AcsRelayChanged(); sensors.currentValid = false; }
    if (changed) AppDiag_Write(APP_DIAG_EVENT_FAN_COMMAND, APP_DIAG_OK, 1);
    __set_PRIMASK(irqState);
}

/**
 * @brief Выключает реле вентилятора и обновляет флаг состояния.
 */
void Control_FanOff(void)
{
    uint32_t irqState = __get_PRIMASK();
    __disable_irq();
    AccountRuntime();
    bool changed = FLAG_FAN_CHECK;
    if (changed) { AppHistory_MarkFanRun(); }
    HAL_GPIO_WritePin(RELAY1_FAN_GUESS_GPIO_Port, RELAY1_FAN_GUESS_Pin, GPIO_PIN_RESET);
    FLAG_FAN_OFF;
    if (changed) { AcsRelayChanged(); sensors.currentValid = false; }
    if (changed) AppDiag_Write(APP_DIAG_EVENT_FAN_COMMAND, APP_DIAG_OK, 0);
    __set_PRIMASK(irqState);
}

#ifdef APP_USE_HEAT
/**
 * @brief Включает реле нагревателя и обновляет флаг состояния.
 */
void Control_HeatOn(void)
{
    uint32_t irqState = __get_PRIMASK();
    __disable_irq();
    AccountRuntime();
    HAL_GPIO_WritePin(RELAY2_HEAT_GUESS_GPIO_Port, RELAY2_HEAT_GUESS_Pin, GPIO_PIN_SET);
    FLAG_HEAT_ON;
    __set_PRIMASK(irqState);
}

/**
 * @brief Выключает реле нагревателя и обновляет флаг состояния.
 */
void Control_HeatOff(void)
{
    uint32_t irqState = __get_PRIMASK();
    __disable_irq();
    AccountRuntime();
    HAL_GPIO_WritePin(RELAY2_HEAT_GUESS_GPIO_Port, RELAY2_HEAT_GUESS_Pin, GPIO_PIN_RESET);
    FLAG_HEAT_OFF;
    __set_PRIMASK(irqState);
}
#endif

/**
 * @brief Включает зуммер на заданное время, блокируя вызов.
 * @param ms Длительность, мс.
 */
void Control_Beep(uint32_t ms)
{
    HAL_GPIO_WritePin(BEEP_GUESS_GPIO_Port, BEEP_GUESS_Pin, GPIO_PIN_SET);
    HAL_Delay(ms);
    HAL_GPIO_WritePin(BEEP_GUESS_GPIO_Port, BEEP_GUESS_Pin, GPIO_PIN_RESET);
}

/**
 * @brief Читает один отсчёт канала тока.
 * @param raw Выход для отсчёта АЦП.
 * @return true при успешном чтении.
 */
bool Control_AdcReadRaw(uint16_t *raw)
{
    if (!s_adcCalibrated) { return false; }
    if (HAL_ADC_Start(&hadc1) != HAL_OK)
    {
        return false;
    }

    if (HAL_ADC_PollForConversion(&hadc1, ADC_POLL_TIMEOUT_MS) != HAL_OK)
    {
        HAL_ADC_Stop(&hadc1);
        return false;
    }

    *raw = (uint16_t)HAL_ADC_GetValue(&hadc1);
    HAL_ADC_Stop(&hadc1);
    return true;
}

/**
 * @brief Усредняет отсчёты АЦП с ограничением времени.
 * @param samples Число запрошенных отсчётов.
 * @param budgetUs Предельное время измерения, мкс.
 * @param offset Смещение, 0,1 мВ; NULL для калибровки.
 * @param average Выход для среднего напряжения, 0,1 мВ.
 * @param valid Выход для числа корректных отсчётов.
 * @return true при наличии достаточных отсчётов.
 */
typedef struct
{
    uint16_t min;
    uint16_t max;
} AdcRange;

enum { ADC_MEDIAN_WINDOW = 5U };

static uint16_t MedianAdcSample(const uint16_t window[ADC_MEDIAN_WINDOW])
{
    uint16_t sorted[ADC_MEDIAN_WINDOW];
    memcpy(sorted, window, sizeof(sorted));
    for (unsigned i = 1; i < ADC_MEDIAN_WINDOW; ++i)
    {
        uint16_t sample = sorted[i];
        unsigned j = i;
        while (j > 0 && sorted[j - 1] > sample)
        {
            sorted[j] = sorted[j - 1];
            --j;
        }
        sorted[j] = sample;
    }
    return sorted[ADC_MEDIAN_WINDOW / 2U];
}

static bool MeasureAdcSeries(unsigned samples, uint32_t budgetUs, const uint16_t *offset,
                             uint32_t *average, unsigned *valid, AdcRange *range)
{
    uint32_t start = DWT_Cycles();
    uint32_t sum = 0;
    unsigned allowedFailures = samples / 10U;
    uint16_t window[ADC_MEDIAN_WINDOW];
    unsigned next = 0;
    *valid = 0;

    for (unsigned i = 0; i < samples && DWT_ElapsedUs(start) < budgetUs; ++i)
    {
        uint16_t raw;
        if (!Control_AdcReadRaw(&raw))
        {
            if (i + 1U - *valid > allowedFailures) { break; }
            continue;
        }
        if (range)
        {
            if (raw < range->min) { range->min = raw; }
            if (raw > range->max) { range->max = raw; }
        }
        ++*valid;
        if (offset != NULL)
        {
            window[next] = raw;
            next = (next + 1U) % ADC_MEDIAN_WINDOW;
            if (*valid < ADC_MEDIAN_WINDOW) { continue; }
            raw = MedianAdcSample(window);
        }
        /* Напряжение хранится в десятых долях мВ для сохранения точности. */
        uint32_t voltage = (uint32_t)raw * APP_UREF_VCC * 10U / 4095U;
        if (offset != NULL)
        {
            voltage = voltage >= *offset ? voltage - *offset : *offset - voltage;
        }
        sum += voltage;
    }
    /* Недостаточное число отсчётов делает среднее недостоверным. */
    if (*valid < samples - allowedFailures) { return false; }
    unsigned count = offset != NULL ? *valid - (ADC_MEDIAN_WINDOW - 1U) : *valid;
    *average = sum / count;
    return true;
}

/**
 * @brief Определяет нулевое смещение датчика тока.
 * @param offset Выход для нулевого смещения, 0,1 мВ.
 * @return true при успешной калибровке.
 */
static bool CalibrateCurrentOffset(uint16_t *offset, AdcRange *range)
{
    if (!s_adcCalibrated) { return false; }
    uint32_t average;
    unsigned valid;
    bool ok = MeasureAdcSeries(APP_CALIBR_SAMPLES, 250000U, NULL, &average, &valid, range);
    AppDiag_Write(APP_DIAG_EVENT_ADC_CALIBRATION, ok ? APP_DIAG_OK : APP_DIAG_INIT_FAIL, valid);
    if (ok) { *offset = (uint16_t)average; }
    return ok;
}

bool Control_CalibrACS758(uint16_t *offset)
{
    return CalibrateCurrentOffset(offset, NULL);
}

/**
 * @brief Обновляет используемое смещение датчика тока.
 */
static void ApplyCurrentOffset(void)
{
    if (APP_GETBIT(setting.flag, fAUTO))
    {
        sensors.offsetACS758 = sensors.autoACS758;
    }
    else
    {
        uint32_t manual = setting.constACS758 * 10U;
        sensors.offsetACS758 = manual > UINT16_MAX ? UINT16_MAX : (uint16_t)manual;
    }
    sensors.currentValid = false;
}

void Control_UpdateCurrentOffset(void)
{
    if (Control_CalibrACS758(&sensors.autoACS758)) { sensors.autoOffsetValid = true; }
    ApplyCurrentOffset();
}

void Control_WaitForCurrentSensor(void)
{
    s_startupCurrentPending = true;
    AppSelfTest_Update(APP_SELFTEST_CURRENT, APP_SELFTEST_RUNNING, APP_DIAG_OK);
}

static AppDiagCode CalibrateValidatedCurrentOffset(void)
{
    AdcRange range = { .min = UINT16_MAX };
    uint16_t offset;
    AppDiagCode code = APP_DIAG_OK;
    if (!CalibrateCurrentOffset(&offset, &range))
    {
        code = s_adcCalibrated ? APP_DIAG_INIT_FAIL : APP_DIAG_ADC_HW_CALIBRATION;
    }
    else
    {
        enum { ADC_RAIL_MARGIN = 16U, ADC_MAX_SPREAD = 100U };
        uint16_t spread = range.max - range.min;
        if (range.min < ADC_RAIL_MARGIN || range.max > 4095U - ADC_RAIL_MARGIN)
        {
            code = APP_DIAG_ADC_RAIL;
        }
        else if (spread > ADC_MAX_SPREAD) { code = APP_DIAG_ADC_SPREAD; }
        AppDiag_Write(APP_DIAG_EVENT_ADC_ZERO, code, ((uint32_t)offset << 16) | spread);
        if (code == APP_DIAG_OK)
        {
            sensors.autoACS758 = offset;
            sensors.autoOffsetValid = true;
        }
    }
    return code;
}

CurrentCalibrationStatus Control_ReadCurrentCalibration(uint16_t *offset)
{
    uint32_t irqState = __get_PRIMASK();
    __disable_irq();
    CurrentCalibrationStatus status = s_currentCalibrationStatus;
    *offset = status == CURRENT_CAL_OK ? s_currentCalibrationOffset : 0;
    __set_PRIMASK(irqState);
    return status;
}

static void RunCurrentCalibration(void)
{
    if (s_rebootRequested || s_startupCurrentPending || FLAG_FAN_CHECK || Control_MotorTestActive())
    {
        s_currentCalibrationStatus = CURRENT_CAL_BUSY;
        return;
    }
    if (!APP_GETBIT(setting.flag, fAUTO))
    {
        s_currentCalibrationStatus = CURRENT_CAL_MANUAL;
        return;
    }
    if (CalibrateValidatedCurrentOffset() != APP_DIAG_OK)
    {
        s_currentCalibrationStatus = CURRENT_CAL_FAILED;
        return;
    }
    ApplyCurrentOffset();
    s_currentCalibrationOffset = sensors.offsetACS758;
    s_currentCalibrationStatus = CURRENT_CAL_OK;
}

bool Control_TestCurrentSensor(bool retryAllowed)
{
    if (FLAG_FAN_CHECK)
    {
        AppSelfTest_Update(APP_SELFTEST_CURRENT, APP_SELFTEST_SKIPPED, APP_DIAG_OK);
        s_startupCurrentPending = false;
        return true;
    }

    AppSelfTest_Update(APP_SELFTEST_CURRENT, APP_SELFTEST_RUNNING, APP_DIAG_OK);
    AppDiagCode code = CalibrateValidatedCurrentOffset();
    if (code == APP_DIAG_OK && APP_GETBIT(setting.flag, fAUTO))
    {
        AcsDiagnostic a;
        AcsPublish();
        Control_ReadAcsDiagnostic(&a);
        if (!s_rmsStarted) code = APP_DIAG_ADC_HW_CALIBRATION;
        else if (!a.valid) code = APP_DIAG_INIT_FAIL;
    }
    if (retryAllowed && code != APP_DIAG_OK && code != APP_DIAG_ADC_HW_CALIBRATION)
    {
        return false;
    }
    ApplyCurrentOffset();
    AppSelfTest_Update(APP_SELFTEST_CURRENT,
                       code == APP_DIAG_OK ? APP_SELFTEST_OK : APP_SELFTEST_ERROR, code);
    if (s_startupCurrentPending)
    {
        s_startupCurrentPending = false;
        RecalculateAverages();
    }
    return true;
}

/**
 * @brief Измеряет ток с учётом нулевого смещения.
 * @param offset Нулевое смещение, 0,1 мВ.
 * @param current Выход для измеренного тока, мА.
 * @return true при успешном измерении.
 */
bool Control_MeasureCurrentMA(uint16_t offset, uint16_t *current)
{
    uint32_t average;
    unsigned valid;
    if (!MeasureAdcSeries(APP_CURRENT_SAMPLES, 110000U, &offset, &average, &valid, NULL)) { return false; }
    /* Переводим десятые доли мВ в миллиамперы через чувствительность датчика. */
    uint32_t milliamps = average * 100U / APP_MILIVOLTS_PER_AMP;
    *current = milliamps > UINT16_MAX ? UINT16_MAX : (uint16_t)milliamps;
    return true;
}

/**
 * @brief Обновляет показание тока и признак достоверности.
 */
void Control_UpdateCurrent(void)
{
    AcsPublish();
    if (APP_GETBIT(setting.flag, fAUTO))
    {
        AcsDiagnostic a;
        Control_ReadAcsDiagnostic(&a);
        sensors.currentValid = s_rmsStarted && a.valid;
        if (sensors.currentValid)
        {
            sensors.offsetACS758 = sensors.autoACS758 = a.zero10;
            sensors.autoOffsetValid = true;
            sensors.CurrentACS758 = a.rms;
        }
        return;
    }
    /* Ручное смещение сохраняет прежний способ измерения через ADC1. */
    sensors.currentValid = Control_MeasureCurrentMA(sensors.offsetACS758, &sensors.CurrentACS758);
}

/**
 * @brief Проверяет ток вентилятора по допустимым порогам.
 */
static bool FanCurrentInRange(void)
{
    return sensors.currentValid && sensors.CurrentACS758 >= setting.CurMin &&
           sensors.CurrentACS758 <= setting.CurMax;
}

static void EvaluateFanCurrent(void)
{
    if (!FanCurrentInRange())
    {
        FLAG_TEST_ERR;
    }
    else { FLAG_TEST_OK; }
}

/**
 * @brief Переводит показание в сотые доли с поправкой.
 * @param reading Обрабатываемое значение.
 * @param correction Поправка показаний в сотых долях.
 * @return Скорректированное показание.
 */
static int16_t SampleHundredths(float reading, int16_t correction)
{
    float scaled = reading * 100.0f;
    int32_t corrected = (int32_t)(scaled + (scaled < 0.0f ? -0.5f : 0.5f)) + correction;
    if (corrected < INT16_MIN) { return INT16_MIN; }
    if (corrected > INT16_MAX) { return INT16_MAX; }
    return (int16_t)corrected;
}

/**
 * @brief Вычисляет абсолютную влажность по температуре и влажности.
 * @param t Температура, °C.
 * @param h Относительная влажность, %.
 * @return Абсолютная влажность, г/м³.
 */
float Control_CalculationAbsH(float t, float h)
{
    float e = expf((17.67f * t) / (t + 243.5f));
    return (6.112f * e * h * 2.1674f) / (273.15f + t);
}

/**
 * @brief Читает датчик и обновляет окно корректных измерений.
 * @param sensor Дескриптор датчика DHT22.
 * @param window Окно корректных измерений датчика.
 * @param temperatureCorrection Поправка показаний в сотых долях.
 * @param humidityCorrection Поправка показаний в сотых долях.
 * @return Код результата чтения.
 */
static uint8_t ReadDht(DHT22_Handle *sensor, DhtWindow *window)
{
    float temperature, humidity;
    uint8_t error = (uint8_t)DHT22_Read(sensor, &temperature, &humidity);
    if (error == DHT22_ErrSuccess)
    {
        /* После долгого отказа собираем среднее из свежих замеров. */
        uint32_t now = HAL_GetTick();
        if (now - window->lastSuccess >= 5U * APP_TIME_SCAN_SENSOR) window->count = 0;
        window->lastSuccess = now;
        window->samples[window->next] = (DhtSample){
            SampleHundredths(temperature, 0), SampleHundredths(humidity, 0)
        };
        window->next = (window->next + 1U) % APP_AVERAGE_MAX;
        if (window->count < APP_AVERAGE_MAX) { ++window->count; }
    }
    return error;
}

/**
 * @brief Усредняет показания в окне датчика.
 * @param window Окно корректных замеров.
 * @param temperature Выход для температуры, 0,01 °C.
 * @param relative Выход для относительной влажности, 0,01 %.
 * @param absolute Выход для абсолютной влажности, 0,01 г/м³.
 */
static void AverageDht(const DhtWindow *window, int16_t *temperature,
                       int16_t *relative, int16_t *absolute,
                       int16_t temperatureCorrection, int16_t humidityCorrection)
{
    unsigned count = setting.averageWindow;
    if (count < APP_AVERAGE_MIN || count > APP_AVERAGE_MAX) { count = APP_AVERAGE_DEFAULT; }
    if (count > window->count) { count = window->count; }
    if (count == 0) { return; }

    int32_t tempSum = 0, humiditySum = 0;
    unsigned index = window->next;
    for (unsigned i = 0; i < count; ++i)
    {
        /* Обходим кольцевое окно от самых свежих замеров. */
        index = index == 0 ? APP_AVERAGE_MAX - 1U : index - 1U;
        int32_t temp = (int32_t)window->samples[index].temperature + temperatureCorrection;
        int32_t humidity = (int32_t)window->samples[index].humidity + humidityCorrection;
        if (temp < INT16_MIN) temp = INT16_MIN;
        if (temp > INT16_MAX) temp = INT16_MAX;
        if (humidity < 0) humidity = 0;
        if (humidity > 10000) humidity = 10000;
        tempSum += temp;
        humiditySum += humidity;
    }
    *temperature = (int16_t)(tempSum / (int32_t)count);
    *relative = (int16_t)(humiditySum / (int32_t)count);
    /* Абсолютную влажность вычисляем по усреднённым температуре и влажности. */
    float absHundredths = Control_CalculationAbsH(*temperature / 100.0f, *relative / 100.0f) * 100.0f;
    if (isnan(absHundredths)) { absHundredths = 0; }
    if (absHundredths > INT16_MAX) { absHundredths = INT16_MAX; }
    if (absHundredths < INT16_MIN) { absHundredths = INT16_MIN; }
    *absolute = (int16_t)absHundredths;
}

/**
 * @brief Пересчитывает усреднённые показания обоих датчиков.
 */
static void RecalculateAverages(void)
{
    AverageDht(&s_inWindow, &sensors.av_tIn, &sensors.av_relHIn, &sensors.av_absHIn,
               setting.eTIN, setting.eHIN);
    AverageDht(&s_outWindow, &sensors.av_tOut, &sensors.av_relHOut, &sensors.av_absHOut,
               setting.eTOUT, setting.eHOUT);
    /* Решение допустимо только при корректном чтении обоих датчиков. */
    if (s_inWindow.count != 0 && s_outWindow.count != 0 &&
        sensors.inErr == DHT22_ErrSuccess && sensors.outErr == DHT22_ErrSuccess)
    {
        Control_CheckOn();
    }
    else if (setting.mode != HOOD_ON)
    {
        sensors.fanReason = setting.mode == BLOCK_OFF ? FAN_DISABLED : FAN_SENSOR_ERROR;
        if (s_dhtFailedPolls >= DHT_FAN_STOP_FAILURES) { Control_FanOff(); }
#ifdef APP_USE_HEAT
        Control_HeatOff();
#endif
    }
}

/**
 * @brief Регистрирует результат чтения датчика.
 * @param observation Состояние подавления повторных событий.
 * @param event Идентификатор диагностического события.
 * @param status Код состояния операции.
 */
static void LogDht(AppDiagObservation *observation, AppDiagEvent event, uint8_t status)
{
    AppDiagCode code = APP_DIAG_DHT_DATA;
    if (status == DHT22_ErrSuccess) { code = APP_DIAG_OK; }
    else if (status >= DHT22_ErrStartLow && status <= DHT22_ErrDataEOF)
    {
        code = APP_DIAG_DHT_SIGNAL;
    }
    else if (status == DHT22_ErrDataChecksum) { code = APP_DIAG_DHT_CRC; }
    AppDiag_Observe(observation, event, code, status);
}

/**
 * @brief Опросит датчики и при успешном чтении проверяет управление.
 */
static bool MeasureDht(bool retry)
{
    if (FLAG_FAN_CHECK && s_motorTestPhase == MOTOR_TEST_IDLE &&
        HAL_GetTick() - s_fanStartTick >= 5000U)
    {
        EvaluateFanCurrent();
    }

    bool readIn = !retry || sensors.inErr != DHT22_ErrSuccess;
    bool readOut = !retry || sensors.outErr != DHT22_ErrSuccess;
    if (readIn)
    {
        sensors.inErr = ReadDht(&s_dhtIn, &s_inWindow);
        if (sensors.inErr != DHT22_ErrSuccess) { ++sensors.numErrIn; }
        LogDht(&s_dhtInDiag, APP_DIAG_EVENT_DHT_IN, sensors.inErr);
    }
    if (readOut)
    {
        if (readIn) { osDelay(10); }
        sensors.outErr = ReadDht(&s_dhtOut, &s_outWindow);
        if (sensors.outErr != DHT22_ErrSuccess) { ++sensors.numErrOut; }
        LogDht(&s_dhtOutDiag, APP_DIAG_EVENT_DHT_OUT, sensors.outErr);
    }
    bool ok = sensors.inErr == DHT22_ErrSuccess && sensors.outErr == DHT22_ErrSuccess;
    if (ok) { s_dhtFailedPolls = 0; }
    else if (s_dhtFailedPolls < DHT_FAN_STOP_FAILURES) { ++s_dhtFailedPolls; }

    RecalculateAverages();
    return ok;
}

bool Control_Measurement(void)
{
    return MeasureDht(false);
}

bool Control_TestSensors(bool retry)
{
    AppSelfTest_Update(APP_SELFTEST_SENSORS, APP_SELFTEST_RUNNING, APP_DIAG_OK);
    bool ok = MeasureDht(retry);
    if (ok)
    {
        AppSelfTest_Update(APP_SELFTEST_SENSORS, APP_SELFTEST_OK, APP_DIAG_OK);
    }
    else if (retry)
    {
        AppDiagCode code = APP_DIAG_SELFTEST_DHT_OUT;
        if (sensors.inErr != DHT22_ErrSuccess)
        {
            code = sensors.outErr != DHT22_ErrSuccess
                ? APP_DIAG_SELFTEST_DHT_BOTH : APP_DIAG_SELFTEST_DHT_IN;
        }
        AppSelfTest_Update(APP_SELFTEST_SENSORS, APP_SELFTEST_ERROR, code);
    }
    return ok;
}

bool Control_HasFault(void)
{
    return !s_adcCalibrated || (APP_GETBIT(setting.flag, fAUTO) && !s_rmsStarted) ||
           s_dhtFailedPolls >= DHT_FAN_STOP_FAILURES || !FLAG_TEST_CHECK;
}

bool Control_MotorTestActive(void)
{
    return s_motorTestPhase != MOTOR_TEST_IDLE || s_fanServiceStatus == FAN_SERVICE_RUNNING;
}

FanServiceStatus Control_ReadFanServiceTest(uint16_t *current)
{
    uint32_t irqState = __get_PRIMASK();
    __disable_irq();
    FanServiceStatus status = s_fanServiceStatus;
    *current = (status == FAN_SERVICE_OK || status == FAN_SERVICE_OUT_OF_RANGE) ? s_fanServiceCurrent : 0;
    __set_PRIMASK(irqState);
    return status;
}

static void StartFanServiceTest(void)
{
    if (s_rebootRequested || s_motorTestPhase != MOTOR_TEST_IDLE)
    {
        s_fanServiceStatus = FAN_SERVICE_CANCELLED;
        return;
    }
    if (!(APP_GETBIT(setting.flag, fAUTO) ? s_rmsStarted : s_adcCalibrated)) { s_fanServiceStatus = FAN_SERVICE_NO_CURRENT; return; }

    s_motorWasOn = FLAG_FAN_CHECK;
    if (!s_motorWasOn)
    {
        Control_FanOn();
    }
    s_motorTestPhaseTick = HAL_GetTick();
    s_fanServiceStatus = FAN_SERVICE_RUNNING;
}

static bool PollFanServiceTest(void)
{
    if (!s_rebootRequested && HAL_GetTick() - s_motorTestPhaseTick < FAN_SERVICE_DURATION_MS)
    {
        if (APP_GETBIT(setting.flag, fAUTO)) Control_UpdateCurrent();
        return true;
    }

    FanServiceStatus result = FAN_SERVICE_CANCELLED;
    if (!s_rebootRequested)
    {
        Control_UpdateCurrent();
        if (sensors.currentValid)
        {
            s_fanServiceCurrent = sensors.CurrentACS758;
            result = FanCurrentInRange() ? FAN_SERVICE_OK : FAN_SERVICE_OUT_OF_RANGE;
        }
        else { result = FAN_SERVICE_NO_CURRENT; }
    }
    if (!s_motorWasOn) { Control_FanOff(); }
    s_fanServiceStatus = result;
    return false;
}

uint32_t Control_VentilationSeconds(void)
{
    uint32_t irqState = __get_PRIMASK();
    __disable_irq();
    int32_t remaining = s_ventilationActive ? (int32_t)(s_ventilationDeadline - HAL_GetTick()) : 0;
    __set_PRIMASK(irqState);
    return remaining > 0 ? ((uint32_t)remaining + 999U) / 1000U : 0;
}

static bool VentilationAllowed(void)
{
    uint16_t minimum, difference;
    Control_ModeThresholds(setting.mode, &minimum, &difference);
    if (minimum < APP_TEMP_LOW) { minimum = APP_TEMP_LOW; }
    return setting.mode != BLOCK_OFF && !s_startupCurrentPending && !s_rebootRequested &&
        s_inWindow.count != 0 && s_outWindow.count != 0 &&
        sensors.inErr == DHT22_ErrSuccess && sensors.outErr == DHT22_ErrSuccess &&
        sensors.av_tIn > (int16_t)minimum;
}

void Control_PollVentilationTimer(void)
{
    if (!s_ventilationActive || (Control_VentilationSeconds() && VentilationAllowed())) { return; }
    FinishVentilation();
}

static void FinishVentilation(void)
{
    s_ventilationActive = false;
    if (Control_MotorTestActive()) { return; }
    if (setting.mode == HOOD_ON || VentilationAllowed())
    {
        Control_CheckOn();
    }
    else if (setting.mode == BLOCK_OFF)
    {
        StopForBlockOff();
    }
    else
    {
        Control_FanOff();
        sensors.fanReason = FAN_WAIT;
    }
}

/**
 * @brief Применяет решение о включении вентилятора и нагревателя.
 */
void Control_CheckOn(void)
{
    if (s_startupCurrentPending) { return; }
    TYPE_MODE mode = ControlPolicy_NormalizeMode(setting.mode);
    /* Выключенный режим останавливает исполнительные устройства даже во время теста. */
    if (mode == BLOCK_OFF) { StopForBlockOff(); return; }
    if (s_motorTestPhase != MOTOR_TEST_IDLE) { return; }
    if (s_ventilationActive && VentilationAllowed() && Control_VentilationSeconds())
    {
#ifdef APP_USE_HEAT
        Control_HeatOff();
#endif
        sensors.fanReason = FAN_TIMED;
        if (!FLAG_FAN_CHECK) { Control_FanOn(); }
        return;
    }

    const ControlDecision decision = ControlPolicy_Evaluate(
        mode, sensors.av_tIn, sensors.av_tOut,
        sensors.av_absHIn, sensors.av_absHOut, FLAG_FAN_CHECK
#ifdef APP_USE_HEAT
        , FLAG_HEAT_CHECK
#endif
    );
#ifdef APP_USE_HEAT
    if (decision.heat == CONTROL_RELAY_OFF) { Control_HeatOff(); }
#endif
    sensors.fanReason = decision.reason;
    if (decision.fan == CONTROL_RELAY_ON) { Control_FanOn(); }
    else if (decision.fan == CONTROL_RELAY_OFF) { Control_FanOff(); }
#ifdef APP_USE_HEAT
    if (decision.heat == CONTROL_RELAY_ON) { Control_HeatOn(); }
#endif
}

/**
 * @brief Измеряет ток в ходе проверки двигателя.
 */
static void MeasureMotorTestCurrent(void)
{
    Control_UpdateCurrent();
    EvaluateFanCurrent();
}

/**
 * @brief Включает двигатель для самотеста.
 */
static void StartMotorForTest(void)
{
    Control_FanOn();
    s_motorTestPhaseTick = HAL_GetTick();
    s_motorTestPhase = MOTOR_TEST_STARTING;
}

/**
 * @brief Запускает последовательность проверки двигателя.
 */
void Control_StartMotorTest(void)
{
    if (s_startupCurrentPending || setting.mode == BLOCK_OFF || Control_MotorTestActive() ||
        s_fanServiceStatus == FAN_SERVICE_QUEUED) { return; }
    if (setting.mode != HOOD_ON &&
        (s_inWindow.count == 0 || s_outWindow.count == 0 ||
         sensors.inErr != DHT22_ErrSuccess || sensors.outErr != DHT22_ErrSuccess))
    {
        return;
    }
    s_motorWasOn = FLAG_FAN_CHECK;
    /* Динамический ноль позволяет проверять работающий двигатель без остановки. */
    if (s_motorWasOn) { MeasureMotorTestCurrent(); }
    else { StartMotorForTest(); }
}

/**
 * @brief Продвигает самотест двигателя без ожидания завершения.
 * @return true, пока тест активен.
 */
bool Control_PollMotorTest(void)
{
    if (s_fanServiceStatus == FAN_SERVICE_RUNNING) { return PollFanServiceTest(); }
    if (s_motorTestPhase == MOTOR_TEST_IDLE) { return false; }
    if (setting.mode == BLOCK_OFF) { StopForBlockOff(); return false; }

    /* Вычитание беззнаковых меток учитывает переполнение таймера. */
    uint32_t elapsed = HAL_GetTick() - s_motorTestPhaseTick;
    if (s_motorTestPhase == MOTOR_TEST_STARTING && elapsed >= 5000U)
    {
        MeasureMotorTestCurrent();
        s_motorTestPhaseTick = HAL_GetTick();
        s_motorTestPhase = s_motorWasOn ? MOTOR_TEST_IDLE : MOTOR_TEST_FINISHING;
    }
    else if (s_motorTestPhase == MOTOR_TEST_FINISHING && elapsed >= 2000U)
    {
        Control_FanOff();
        s_motorTestPhase = MOTOR_TEST_IDLE;
    }
    return s_motorTestPhase != MOTOR_TEST_IDLE;
}
