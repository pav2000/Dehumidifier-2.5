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

/** Хранит состояние устройства и историю показаний, публикует согласованные снимки. */

#include <string.h>
#include "app_config.h"
#include "control.h"
#include "control_policy.h"
#include "stm32f1xx_hal.h"
#include "cmsis_os2.h"
#include "FreeRTOS.h"

const char *AppModeNames[APP_NUM_SETTING] =
{
    "Выключено",
    "Режим вытяжки",
    "Охлаждение T>10 dT>5",
    "Осушение T>+3 dH>0.3",
    "Осушение T>+3 dH>0.6",
    "Осушение T>+4 dH>0.4",
    "Осушение T>+4 dH>0.8",
    "Осушение T>+5 dH>0.8"
}; /**< Названия режимов по индексам TYPE_MODE. */

type_setting_eeprom setting; /**< Текущие настройки устройства. */
volatile uint16_t appCpuPermille; /**< Загрузка ядра с учётом прерываний, 0…1000. */
type_sensors        sensors; /**< Показания датчиков и состояние исполнительных устройств. */
static AppHistoryPoint s_history[APP_CHART_POINT]; /**< Кольцевой буфер точек истории. */
static StaticSemaphore_t s_historyMutexStorage; /**< Память мьютекса истории. */
static osMutexId_t s_historyMutex; /**< Мьютекс записи и длительного чтения истории. */
static unsigned s_nextPoint; /**< Индекс следующей точки истории. */
static uint32_t s_historyTick; /**< Метка времени последнего обновления истории, мс. */
static volatile uint32_t s_historyRevision; /**< Версия истории на экране. */
static bool s_fanRan; /**< Признак работы вентилятора в текущем интервале истории. */
uint8_t appNetworkFlags; /**< Флаги состояния сетевых служб. */
static struct
{
    uint8_t hour, /**< Часы местного времени. */ minute; /**< Минуты местного времени. */
    bool linkUp, /**< Признак физического сетевого соединения. */ rtcReadable, /**< Признак успешного чтения RTC. */ clockValid; /**< Признак достоверного времени. */
} s_networkStatus; /**< Сетевое состояние и показания часов для публикации. */
static AppStatus s_status; /**< Опубликованный снимок состояния устройства. */

/**
 * @brief Публикует согласованный снимок состояния устройства.
 */
void AppState_PublishStatus(void)
{
    AppStatus status = {
        .numErrIn = sensors.numErrIn, .numErrOut = sensors.numErrOut,
        .tempIn = sensors.av_tIn, .tempOut = sensors.av_tOut,
        .relIn = sensors.av_relHIn, .relOut = sensors.av_relHOut,
        .absIn = sensors.av_absHIn, .absOut = sensors.av_absHOut,
        .current = sensors.CurrentACS758, .offset = sensors.offsetACS758,
        .currentValid = sensors.currentValid,
        .configFlags = setting.flag, .mode = (uint8_t)setting.mode,
        .fanReason = Control_MotorTestActive() ? FAN_TESTING : sensors.fanReason,
        .inErr = sensors.inErr, .outErr = sensors.outErr, .flags = sensors.flags
    };
    uint32_t irqState = __get_PRIMASK();
    __disable_irq();
    s_status = status;
    __set_PRIMASK(irqState);
}

/**
 * @brief Копирует опубликованный снимок состояния.
 * @param status Выход для снимка состояния.
 */
void AppState_ReadStatus(AppStatus *status)
{
    uint32_t irqState = __get_PRIMASK();
    __disable_irq();
    *status = s_status;
    status->flags |= appNetworkFlags;
    status->linkUp = s_networkStatus.linkUp;
    status->rtcReadable = s_networkStatus.rtcReadable;
    status->clockValid = s_networkStatus.clockValid;
    status->hour = s_networkStatus.hour;
    status->minute = s_networkStatus.minute;
    __set_PRIMASK(irqState);
}

/**
 * @brief Копирует текущие настройки.
 * @param config Выход для копии настроек.
 */
void AppState_CopySettings(type_setting_eeprom *config)
{
    uint32_t irqState = __get_PRIMASK();
    __disable_irq();
    memcpy(config, &setting, sizeof(*config));
    __set_PRIMASK(irqState);
}

/**
 * @brief Обновляет сетевое состояние и показания часов.
 * @param linkUp Признак доступности связи или часов.
 * @param rtcReadable Признак доступности связи или часов.
 * @param clockValid Признак достоверного времени.
 * @param hour Часы или минуты местного времени.
 * @param minute Часы или минуты местного времени.
 */
void AppState_SetNetworkStatus(bool linkUp, bool rtcReadable, bool clockValid, uint8_t hour, uint8_t minute)
{
    uint32_t irqState = __get_PRIMASK();
    __disable_irq();
    s_networkStatus.linkUp = linkUp;
    s_networkStatus.rtcReadable = rtcReadable;
    s_networkStatus.clockValid = clockValid;
    s_networkStatus.hour = hour;
    s_networkStatus.minute = minute;
    __set_PRIMASK(irqState);
}

/**
 * @brief Отмечает работу вентилятора в текущем интервале.
 */
void AppHistory_MarkFanRun(void)
{
    s_fanRan = true;
}

/**
 * @brief Создаёт мьютекс истории после инициализации RTOS.
 * @return true при успешном создании.
 */
bool AppHistory_Init(void)
{
    if (s_historyMutex != NULL) { return true; }
    const osMutexAttr_t attributes = {
        .cb_mem = &s_historyMutexStorage, .cb_size = sizeof(s_historyMutexStorage)
    };
    s_historyMutex = osMutexNew(&attributes);
    return s_historyMutex != NULL;
}

/**
 * @brief Закрепляет историю на время чтения без ожидания мьютекса.
 * @return true, если история закреплена.
 */
bool AppHistory_BeginRead(void)
{
    return s_historyMutex != NULL && osMutexAcquire(s_historyMutex, 0) == osOK;
}

/**
 * @brief Освобождает историю в задаче, захватившей мьютекс.
 */
void AppHistory_EndRead(void)
{
    (void)osMutexRelease(s_historyMutex);
}

/**
 * @brief Добавляет точку истории по истечении интервала.
 * @param now Монотонная метка времени, мс.
 */
void AppHistory_Update(uint32_t now)
{
    /* Разность меток сохраняет корректность при переполнении таймера. */
    uint32_t elapsed = now - s_historyTick;
    if (elapsed < APP_TIME_PRINT_CHART) { return; }
    /* Сетевое чтение не должно задерживать управление и watchdog. */
    if (s_historyMutex == NULL || osMutexAcquire(s_historyMutex, 0) != osOK) { return; }
    s_historyTick = now - elapsed % APP_TIME_PRINT_CHART;

    uint32_t irqState = __get_PRIMASK();
    __disable_irq();
    s_history[s_nextPoint] = (AppHistoryPoint){
        sensors.av_tIn, sensors.av_tOut, sensors.av_absHIn, sensors.av_absHOut,
        s_fanRan || FLAG_FAN_CHECK,
        APP_HISTORY_RECORDED |
        ((sensors.inErr == 0 && sensors.av_tIn != APP_TEMP_UNREAD) ? APP_HISTORY_IN_VALID : 0U) |
        ((sensors.outErr == 0 && sensors.av_tOut != APP_TEMP_UNREAD) ? APP_HISTORY_OUT_VALID : 0U)
    };
    s_fanRan = false;
    s_nextPoint = (s_nextPoint + 1U) % APP_CHART_POINT;
    ++s_historyRevision;
    __set_PRIMASK(irqState);
    (void)osMutexRelease(s_historyMutex);
}

/**
 * @brief Читает номер версии истории.
 * @return Текущая версия истории.
 */
uint32_t AppHistory_Revision(void)
{
    return s_historyRevision;
}

/**
 * @brief Читает точку истории с проверкой версии.
 * @param revision Версия данных для согласованного чтения или сохранения.
 * @param index Индекс запрашиваемого элемента.
 * @param point Выход для точки истории.
 * @return true, если точка доступна.
 */
bool AppHistory_Read(uint32_t revision, unsigned index, AppHistoryPoint *point)
{
    uint32_t irqState = __get_PRIMASK();
    __disable_irq();
    bool available = revision == s_historyRevision && index < APP_CHART_POINT;
    if (available)
    {
        *point = s_history[(s_nextPoint + index) % APP_CHART_POINT];
    }
    __set_PRIMASK(irqState);
    return available;
}

/**
 * @brief Загружает заводские настройки и начальное состояние.
 */
void AppState_LoadDefaults(void)
{
    uint16_t i;

    memset(&setting, 0, sizeof(setting));
    strncpy(setting.name, "Dehumidifier pav2000", sizeof(setting.name) - 1);
    setting.mode         = BLOCK_OFF;
    setting.averageWindow = APP_AVERAGE_DEFAULT;
    setting.flag         = 0;
    APP_SETBIT1(setting.flag, fBEEP);
    APP_SETBIT1(setting.flag, fDHCP);
    APP_SETBIT1(setting.flag, fAUTO);
    setting.hour_unit  = 0;
    strncpy(setting.ntpServer, "88.147.254.235", sizeof(setting.ntpServer) - 1);
    setting.timezoneMinutes = 180;
    setting.hour_motor = 0;
    setting.hour_heat  = 0;
    setting.CurMin     = 400;
    setting.CurMax     = 1000;
    setting.constACS758 = 2519;
    setting.ip[0] = 192; setting.ip[1] = 168; setting.ip[2] = 1; setting.ip[3] = 176;
    setting.dns[0] = 192; setting.dns[1] = 168; setting.dns[2] = 1; setting.dns[3] = 1;
    setting.gateway[0] = 192; setting.gateway[1] = 168; setting.gateway[2] = 1; setting.gateway[3] = 1;
    setting.mask[0] = 255; setting.mask[1] = 255; setting.mask[2] = 255; setting.mask[3] = 0;

    memset(&sensors, 0, sizeof(sensors));
    sensors.av_tOut    = APP_TEMP_UNREAD; sensors.av_tIn    = APP_TEMP_UNREAD;
    sensors.av_relHOut = 5555;  sensors.av_relHIn = 5555;
    sensors.av_absHOut = 5555;  sensors.av_absHIn = 5555;
    sensors.CurrentACS758 = 0;
    sensors.currentValid = false;
    sensors.autoOffsetValid = false;
    sensors.fanReason = FAN_WAIT;
    sensors.flags = 0x00;
    appNetworkFlags = 0;
    memset(&s_networkStatus, 0, sizeof(s_networkStatus));
    FLAG_FAN_OFF;
#ifdef APP_USE_HEAT
    FLAG_HEAT_OFF;
#endif
    FLAG_TEST_OK;
    FLAG_NTP_ERR;

    for (i = 0; i < APP_CHART_POINT; i++)
    {
        s_history[i] = (AppHistoryPoint){.tempIn = -3000, .tempOut = -3000};
    }
    s_nextPoint = 0;
    s_historyTick = 0;
    s_historyRevision = 0;
    s_fanRan = false;
    AppState_PublishStatus();
}
