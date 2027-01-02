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

/** Определяет режимы, настройки и общие данные состояния устройства. */

#ifndef APP_CONFIG_H
#define APP_CONFIG_H

#include <stdint.h>
#include <stdbool.h>
#include "main.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_DEBUG /**< Вывод отладочной информации. */
/* APP_DEMO ускоряет циклы; APP_USE_HEAT разрешает нагреватель. */

#define APP_VERSION    72 /**< Версия прошивки. */

#define APP_GETBIT(b, f)   ((b) & (1U << (f)) ? true : false) /**< Чтение бита. */
#define APP_SETBIT1(b, f)  ((b) |= (1U << (f))) /**< Установка бита. */
#define APP_SETBIT0(b, f)  ((b) &= ~(1U << (f))) /**< Сброс бита. */

#define FAN_BIT   0 /**< Бит состояния вентилятора. */
#define HEAT_BIT  1 /**< Бит состояния нагревателя. */
#define TEST_BIT  2 /**< Бит результата проверки вентилятора. */
#define NTP_BIT   3 /**< Бит успешной синхронизации. */
#define NET_BIT   4 /**< Бит контроля веб-сервера. */

#define fTFT_180   0 /**< Поворот дисплея на 180°. */
#define fTFT_OFF   1 /**< Выключение дисплея. */
#define fDHCP      2 /**< Использование DHCP. */
#define fNTP       3 /**< Синхронизация по NTP. */
#define fUPDATE    4 /**< Автообновление страницы. */
#define fBEEP      5 /**< Разрешение зуммера. */
#define fTEST      6 /**< Ежедневная проверка двигателя. */
#define fFULL_WEB  7 /**< Показ настроек на странице. */
#define fAUTO      8 /**< Динамический ноль и измерение RMS через ADC2. */
#define fTFT_RST   9 /**< Ежедневный сброс дисплея. */

#define APP_dH_OFF          20 /**< Гистерезис влажности, 0,01 г/м³. */
#define APP_dT_OFF          20 /**< Гистерезис температуры, 0,01 °C. */
#define APP_TEMP_LOW        200 /**< Низкая температура, 0,01 °C. */

#define APP_UREF_VCC        3330 /**< Опорное напряжение АЦП, мВ. */
#define APP_CALIBR_SAMPLES  1000 /**< Число отсчётов калибровки. */
#define APP_CURRENT_SAMPLES 400 /**< Число отсчётов тока. */
#define APP_MILIVOLTS_PER_AMP 40 /**< Чувствительность датчика, мВ/А. */

#define APP_AVERAGE_MIN 1U /**< Минимальное окно усреднения. */
#define APP_AVERAGE_MAX 10U /**< Максимальное окно усреднения. */
#define APP_AVERAGE_DEFAULT APP_AVERAGE_MAX /**< Окно усреднения по умолчанию. */

#define APP_CHART_POINT 288 /**< Число точек истории. */
#define APP_TEMP_UNREAD (-5000) /**< Признак отсутствия температуры. */
#define APP_HISTORY_IN_VALID  1U /**< Достоверны внутренние показания. */
#define APP_HISTORY_OUT_VALID 2U /**< Достоверны наружные показания. */
#define APP_HISTORY_RECORDED  4U /**< Точка истории заполнена. */

#ifdef APP_DEMO
  #define APP_TIME_SCAN_SENSOR  1000 /**< Период опроса датчиков, мс. */
  #define APP_TIME_UPDATE_TFT   1000 /**< Период обновления экрана, мс. */
  #define APP_TIME_PRINT_CHART  4000 /**< Период записи истории, мс. */
  #define APP_TIME_HOUR         50000 /**< Длительность учётного часа, мс. */
#else
  #define APP_TIME_SCAN_SENSOR  6000 /**< Период опроса датчиков, мс. */
  #define APP_TIME_UPDATE_TFT   1000 /**< Период обновления экрана, мс. */
  #define APP_TIME_PRINT_CHART  300000 /**< Период записи истории, мс. */
  #define APP_TIME_HOUR         3600000 /**< Длительность учётного часа, мс. */
#endif

#define APP_NUM_SETTING 8 /**< Число режимов работы. */
extern const char *AppModeNames[APP_NUM_SETTING]; /**< Названия режимов по индексам TYPE_MODE. */

/** Режим работы устройства. */
typedef enum
{
    BLOCK_OFF = 0, /**< Устройство выключено. */
    HOOD_ON, /**< Принудительная вентиляция. */
    COOLING, /**< Охлаждение. */
    DEHUMIDIFIER_T3_H3, /**< Осушение с порогами 3 °C и 0,3 г/м³. */
    DEHUMIDIFIER_T3_H6, /**< Осушение с порогами 3 °C и 0,6 г/м³. */
    DEHUMIDIFIER_T4_H4, /**< Осушение с порогами 4 °C и 0,4 г/м³. */
    DEHUMIDIFIER_T4_H8, /**< Осушение с порогами 4 °C и 0,8 г/м³. */
    DEHUMIDIFIER_T5_H8 /**< Осушение с порогами 5 °C и 0,8 г/м³. */
} TYPE_MODE;

/** Настройки устройства в оперативной памяти. */
typedef struct
{
    char     name[24]; /**< Имя устройства или сервера. */
    TYPE_MODE mode; /**< Режим работы. */
    uint16_t flag; /**< Битовые флаги настроек. */
    uint8_t  ip[4]; /**< IPv4-адрес, четыре октета. */
    uint8_t  dns[4]; /**< IPv4-адрес DNS-сервера. */
    uint8_t  gateway[4]; /**< IPv4-адрес шлюза. */
    uint8_t  mask[4]; /**< Маска подсети, четыре октета. */
    uint32_t hour_unit; /**< Наработка блока в интервалах учёта. */
    uint32_t hour_motor; /**< Наработка двигателя в интервалах учёта. */
    uint32_t hour_heat; /**< Наработка нагревателя в интервалах учёта. */
    uint16_t CurMin; /**< Минимальный ток вентилятора, мА. */
    uint16_t CurMax; /**< Максимальный ток вентилятора, мА. */
    uint16_t constACS758; /**< Ручное нулевое смещение датчика тока. */
    int16_t  eTIN; /**< Поправка внутренней температуры, 0,01 °C. */
    int16_t  eTOUT; /**< Поправка наружной температуры, 0,01 °C. */
    int16_t  eHIN; /**< Поправка внутренней влажности, 0,01 %. */
    int16_t  eHOUT; /**< Поправка наружной влажности, 0,01 %. */
    uint8_t  averageWindow; /**< Число корректных замеров для усреднения. */
    char     ntpServer[64]; /**< IPv4-адрес или имя NTP-сервера. */
    int16_t  timezoneMinutes; /**< Смещение часового пояса, мин. */
} type_setting_eeprom;

/** Показания датчиков и состояние исполнительных устройств. */
typedef struct
{
    uint8_t fanReason;
    uint8_t  flags; /**< Флаги исполнительных устройств и проверок. */
    uint8_t  inErr, /**< Код ошибки внутреннего датчика. */ outErr; /**< Код ошибки наружного датчика. */
    uint32_t numErrIn, /**< Число ошибок внутреннего датчика. */ numErrOut; /**< Число ошибок наружного датчика. */

    int16_t  av_tOut, /**< Средняя наружная температура, 0,01 °C. */ av_tIn; /**< Средняя внутренняя температура, 0,01 °C. */
    int16_t  av_relHOut, /**< Средняя наружная влажность, 0,01 %. */ av_relHIn; /**< Средняя внутренняя влажность, 0,01 %. */
    int16_t  av_absHOut, /**< Средняя наружная абсолютная влажность, 0,01 г/м³. */ av_absHIn; /**< Средняя внутренняя абсолютная влажность, 0,01 г/м³. */

    uint16_t CurrentACS758; /**< Измеренный ток, мА. */
    uint16_t offsetACS758; /**< Нулевое смещение датчика, 0,1 мВ. */
    uint16_t autoACS758; /**< Автоматически измеренное смещение, 0,1 мВ. */
    bool currentValid, /**< Признак достоверного измерения тока. */ autoOffsetValid; /**< Признак достоверного автосмещения. */
} type_sensors;

/** Точка истории показаний и работы вентилятора. */
typedef struct
{
    int16_t tempIn, /**< Внутренняя температура или её поправка, 0,01 °C. */ tempOut; /**< Наружная температура или её поправка, 0,01 °C. */
    int16_t absIn, /**< Внутренняя абсолютная влажность, 0,01 г/м³. */ absOut; /**< Наружная абсолютная влажность, 0,01 г/м³. */
    bool fanRan; /**< Признак работы вентилятора за интервал. */
    uint8_t validity; /**< Маска достоверности точки истории. */
} AppHistoryPoint;

/**
 * @brief Добавляет точку истории по истечении интервала.
 * @param now Монотонная метка времени, мс.
 */
void AppHistory_Update(uint32_t now);
/**
 * @brief Отмечает работу вентилятора в текущем интервале.
 */
void AppHistory_MarkFanRun(void);
/**
 * @brief Создаёт мьютекс истории после инициализации RTOS.
 * @return true при успешном создании.
 */
bool AppHistory_Init(void);
/**
 * @brief Закрепляет историю на время чтения без ожидания мьютекса.
 * @return true, если история закреплена до AppHistory_EndRead().
 */
bool AppHistory_BeginRead(void);
/**
 * @brief Освобождает историю после чтения в той же задаче.
 */
void AppHistory_EndRead(void);
/**
 * @brief Читает точку истории с проверкой версии.
 * @param revision Версия данных для согласованного чтения или сохранения.
 * @param index Индекс запрашиваемого элемента.
 * @param point Выход для точки истории.
 * @return true, если точка доступна.
 */
bool AppHistory_Read(uint32_t revision, unsigned index, AppHistoryPoint *point);
/**
 * @brief Читает номер версии истории.
 * @return Текущая версия истории.
 */
uint32_t AppHistory_Revision(void);

/** Снимок состояния для экрана и сети. */
typedef struct
{
    uint32_t numErrIn, /**< Число ошибок внутреннего датчика. */ numErrOut; /**< Число ошибок наружного датчика. */
    int16_t tempIn, /**< Внутренняя температура или её поправка, 0,01 °C. */ tempOut, /**< Наружная температура или её поправка, 0,01 °C. */ relIn, /**< Внутренняя относительная влажность, 0,01 %. */ relOut, /**< Наружная относительная влажность, 0,01 %. */ absIn, /**< Внутренняя абсолютная влажность, 0,01 г/м³. */ absOut; /**< Наружная абсолютная влажность, 0,01 г/м³. */
    uint16_t current, /**< Ток вентилятора, мА. */ offset, /**< Нулевое смещение датчика тока, 0,1 мВ. */ configFlags; /**< Битовые флаги настроек. */
    uint8_t fanReason;
    uint8_t mode, /**< Режим работы. */ inErr, /**< Код ошибки внутреннего датчика. */ outErr, /**< Код ошибки наружного датчика. */ flags, /**< Битовые флаги состояния. */ hour, /**< Часы местного времени. */ minute; /**< Минуты местного времени. */
    bool linkUp, /**< Признак физического сетевого соединения. */ rtcReadable, /**< Признак успешного чтения RTC. */ clockValid, /**< Признак достоверного времени. */ currentValid; /**< Признак достоверного измерения тока. */
} AppStatus;

/**
 * @brief Публикует согласованный снимок состояния устройства.
 */
void AppState_PublishStatus(void);
/**
 * @brief Копирует опубликованный снимок состояния.
 * @param status Выход для снимка состояния.
 */
void AppState_ReadStatus(AppStatus *status);
/**
 * @brief Копирует текущие настройки.
 * @param config Выход для копии настроек.
 */
void AppState_CopySettings(type_setting_eeprom *config);
/**
 * @brief Обновляет сетевое состояние и показания часов.
 * @param linkUp Признак доступности связи или часов.
 * @param rtcReadable Признак доступности связи или часов.
 * @param clockValid Признак достоверного времени.
 * @param hour Часы или минуты местного времени.
 * @param minute Часы или минуты местного времени.
 */
void AppState_SetNetworkStatus(bool linkUp, bool rtcReadable, bool clockValid, uint8_t hour, uint8_t minute);

extern type_setting_eeprom setting; /**< Текущие настройки устройства. */
extern volatile uint16_t appCpuPermille; /**< Загрузка ядра в тысячных долях за интервал TFT. */
extern type_sensors        sensors; /**< Показания датчиков и состояние исполнительных устройств. */
extern uint8_t  appNetworkFlags; /**< Флаги состояния сетевых служб. */

/**
 * @brief Загружает заводские настройки и начальное состояние.
 */
void AppState_LoadDefaults(void);

#define FLAG_FAN_ON      (APP_SETBIT1(sensors.flags, FAN_BIT))
#define FLAG_FAN_OFF     (APP_SETBIT0(sensors.flags, FAN_BIT))
#define FLAG_FAN_CHECK   (APP_GETBIT(sensors.flags, FAN_BIT))

#ifdef APP_USE_HEAT
#define FLAG_HEAT_ON     (APP_SETBIT1(sensors.flags, HEAT_BIT))
#define FLAG_HEAT_OFF    (APP_SETBIT0(sensors.flags, HEAT_BIT))
#define FLAG_HEAT_CHECK  (APP_GETBIT(sensors.flags, HEAT_BIT))
#endif

#define FLAG_TEST_OK     (APP_SETBIT1(sensors.flags, TEST_BIT))
#define FLAG_TEST_ERR    (APP_SETBIT0(sensors.flags, TEST_BIT))
#define FLAG_TEST_CHECK  (APP_GETBIT(sensors.flags, TEST_BIT))

#define FLAG_NTP_OK      (APP_SETBIT1(appNetworkFlags, NTP_BIT))
#define FLAG_NTP_ERR     (APP_SETBIT0(appNetworkFlags, NTP_BIT))
#define FLAG_NTP_CHECK   (APP_GETBIT(appNetworkFlags, NTP_BIT))

#define FLAG_NET_FALSE   (APP_SETBIT1(appNetworkFlags, NET_BIT))
#define FLAG_NET_TRUE    (APP_SETBIT0(appNetworkFlags, NET_BIT))
#define FLAG_NET_CHECK   (APP_GETBIT(appNetworkFlags, NET_BIT))

#ifdef __cplusplus
}
#endif

#endif
