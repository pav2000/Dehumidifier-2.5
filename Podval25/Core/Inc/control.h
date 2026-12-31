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

/** Предоставляет управление исполнительными устройствами, датчиками и командами. */

#ifndef CONTROL_H
#define CONTROL_H

#include <stdint.h>
#include "app_config.h"
#include "acs758.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Настраивает безопасные состояния выходов и калибрует АЦП.
 */
void Control_Init(void);
/**
 * @brief Устанавливает допустимый режим управления.
 * @param mode Режим работы устройства.
 */
void Control_SetMode(TYPE_MODE mode);
/**
 * @brief Возвращает пороги выбранного режима.
 * @param mode Режим работы устройства.
 * @param temperature Выход для температурного порога, 0,01 °C.
 * @param difference Выход для порога разности влажности, 0,01 г/м³.
 */
void Control_ModeThresholds(TYPE_MODE mode, uint16_t *temperature, uint16_t *difference);
/**
 * @brief Обновляет счётчики наработки.
 */
void Control_UpdateRuntime(void);

/** Биты изменяемых полей команды. */
enum
{
    CONTROL_SET_MODE = 1U << 0, /**< Изменить режим. */
    CONTROL_SET_IP = 1U << 1, /**< Изменить IP-адрес. */
    CONTROL_SET_DNS = 1U << 2, /**< Изменить DNS. */
    CONTROL_SET_GATEWAY = 1U << 3, /**< Изменить шлюз. */
    CONTROL_SET_MASK = 1U << 4, /**< Изменить маску. */
    CONTROL_SET_OFFSET = 1U << 5, /**< Изменить смещение тока. */
    CONTROL_SET_MIN_CURRENT = 1U << 6, /**< Изменить порог тока. */
    CONTROL_SET_TEMP_IN = 1U << 7, /**< Изменить внутреннюю температуру. */
    CONTROL_SET_TEMP_OUT = 1U << 8, /**< Изменить наружную температуру. */
    CONTROL_SET_HUM_IN = 1U << 9, /**< Изменить внутреннюю влажность. */
    CONTROL_SET_HUM_OUT = 1U << 10, /**< Изменить наружную влажность. */
    CONTROL_SET_AVERAGE_WINDOW = 1U << 11, /**< Изменить окно усреднения. */
    CONTROL_SET_NTP_SERVER = 1U << 12, /**< Изменить NTP-сервер. */
    CONTROL_SET_TIMEZONE = 1U << 13, /**< Изменить часовой пояс. */
    CONTROL_SAVE_SETTINGS = 1U << 14, /**< Запросить сохранение настроек. */
    CONTROL_TEST_FAN = 1U << 15, /**< Запросить сервисный тест вентилятора. */
    CONTROL_CALIBRATE_CURRENT = 1U << 16,
    CONTROL_VENTILATION_TIMER = 1U << 17,
};

/** Команда изменения настроек. */
typedef struct
{
    uint32_t fields; /**< Маска изменяемых полей команды. */
    uint16_t flagMask, /**< Маска изменяемых флагов. */ flags; /**< Новые значения выбранных флагов. */
    uint16_t offset, /**< Нулевое смещение, 0,1 мВ. */ minCurrent; /**< Нижний порог тока, мА. */
    int16_t tempIn, /**< Поправка внутренней температуры, 0,01 °C. */ tempOut, /**< Поправка наружной температуры, 0,01 °C. */ humIn, /**< Поправка внутренней влажности, 0,01 %. */ humOut; /**< Поправка наружной влажности, 0,01 %. */
    uint8_t ip[4], /**< IPv4-адрес, четыре октета. */ dns[4], /**< IPv4-адрес DNS-сервера. */ gateway[4], /**< IPv4-адрес шлюза. */ mask[4]; /**< Маска подсети, четыре октета. */
    char ntpServer[64]; /**< IPv4-адрес или имя NTP-сервера. */
    int16_t timezoneMinutes; /**< Смещение часового пояса, мин. */
    uint8_t mode; /**< Режим работы. */
    uint8_t averageWindow; /**< Число корректных замеров для усреднения. */
    uint8_t ventilationMinutes;
    bool reset; /**< Запрос перезагрузки после сохранения. */
} ControlCommand;

/**
 * @brief Создаёт очередь команд управления.
 * @return true при успешной инициализации.
 */
bool Control_InitCommands(void);
/**
 * @brief Передаёт команду в очередь управления.
 * @param command Команда изменения настроек.
 * @return true при постановке в очередь.
 */
bool Control_QueueCommand(const ControlCommand *command);
/**
 * @brief Проверяет наличие команд изменения настроек.
 * @return true, если команды ожидают обработки.
 */
bool Control_SettingsCommandPending(void);
/**
 * @brief Проверяет запрос перезагрузки.
 * @return true при наличии запроса.
 */
bool Control_RebootRequested(void);
/**
 * @brief Отменяет ожидающую перезагрузку.
 */
void Control_CancelPendingReset(void);
/**
 * @brief Применяет ожидающие команды к настройкам устройства.
 */
void Control_ApplyCommands(void);
/**
 * @brief Копирует настройки для сохранения и их версию.
 * @param revision Версия данных для согласованного чтения или сохранения.
 * @param config Выход для копии настроек.
 * @param reset Выход для признака перезагрузки.
 * @return true, если требуется сохранение.
 */
bool Control_CopyPendingSave(uint32_t *revision, type_setting_eeprom *config, bool *reset);

/**
 * @brief Включает реле вентилятора и обновляет флаг состояния.
 */
void Control_FanOn(void);
/**
 * @brief Выключает реле вентилятора и обновляет флаг состояния.
 */
void Control_FanOff(void);
#ifdef APP_USE_HEAT
/**
 * @brief Включает реле нагревателя и обновляет флаг состояния.
 */
void Control_HeatOn(void);
/**
 * @brief Выключает реле нагревателя и обновляет флаг состояния.
 */
void Control_HeatOff(void);
#endif

/**
 * @brief Включает зуммер на заданное время, блокируя вызов.
 * @param ms Длительность, мс.
 */
void Control_Beep(uint32_t ms);

/**
 * @brief Читает один отсчёт канала тока.
 * @param raw Выход для отсчёта АЦП.
 * @return true при успешном чтении.
 */
bool Control_AdcReadRaw(uint16_t *raw);

/**
 * @brief Определяет нулевое смещение датчика тока.
 * @param offset Выход для нулевого смещения, 0,1 мВ.
 * @return true при успешной калибровке.
 */
bool Control_CalibrACS758(uint16_t *offset);
/**
 * @brief Измеряет ток с учётом нулевого смещения.
 * @param offset Нулевое смещение, 0,1 мВ.
 * @param current Выход для измеренного тока, мА.
 * @return true при успешном измерении.
 */
bool Control_MeasureCurrentMA(uint16_t offset, uint16_t *current);
/**
 * @brief Обновляет используемое смещение датчика тока.
 */
void Control_UpdateCurrentOffset(void);

/** Удерживает реле выключенными до стартовой проверки датчика тока. */
void Control_WaitForCurrentSensor(void);

/** Проверяет нулевой сигнал. Возвращает false, если нужен повтор. */
bool Control_TestCurrentSensor(bool retryAllowed);
/**
 * @brief Обновляет показание тока и признак достоверности.
 */
void Control_UpdateCurrent(void);

/**
 * @brief Вычисляет абсолютную влажность по температуре и влажности.
 * @param t Температура, °C.
 * @param h Относительная влажность, %.
 * @return Абсолютная влажность, г/м³.
 */
float Control_CalculationAbsH(float t, float h);

/**
 * @brief Опросит датчики и при успешном чтении проверяет управление.
 * @return true, если оба датчика успешно прочитаны в этом опросе.
 */
bool Control_Measurement(void);

/** Выполняет начальный замер или повторяет чтение датчиков, давших ошибку. */
bool Control_TestSensors(bool retry);
bool Control_HasFault(void);
bool Control_MotorTestActive(void);

typedef enum
{
    FAN_SERVICE_IDLE,
    FAN_SERVICE_QUEUED,
    FAN_SERVICE_RUNNING,
    FAN_SERVICE_OK,
    FAN_SERVICE_OUT_OF_RANGE,
    FAN_SERVICE_NO_CURRENT,
    FAN_SERVICE_CANCELLED
} FanServiceStatus;

/** Возвращает состояние сервисного теста и измеренный ток в мА. */
FanServiceStatus Control_ReadFanServiceTest(uint16_t *current);

typedef enum
{
    CURRENT_CAL_IDLE,
    CURRENT_CAL_PENDING,
    CURRENT_CAL_OK,
    CURRENT_CAL_BUSY,
    CURRENT_CAL_MANUAL,
    CURRENT_CAL_FAILED
} CurrentCalibrationStatus;

CurrentCalibrationStatus Control_ReadCurrentCalibration(uint16_t *offset);

/**
 * @brief Применяет решение о включении вентилятора и нагревателя.
 */
void Control_CheckOn(void);
void Control_PollVentilationTimer(void);
uint32_t Control_VentilationSeconds(void);

/**
 * @brief Запускает последовательность проверки двигателя.
 */
void Control_StartMotorTest(void);
/**
 * @brief Продвигает самотест двигателя без ожидания завершения.
 * @return true, пока тест активен.
 */
bool Control_PollMotorTest(void);

#ifdef __cplusplus
}
#endif

#endif
