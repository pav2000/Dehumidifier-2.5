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

/** Описывает выбор действий реле по режиму и показаниям датчиков. */

#ifndef CONTROL_POLICY_H
#define CONTROL_POLICY_H

#include "app_config.h"

/** Действие над реле. */
typedef enum
{
    CONTROL_RELAY_KEEP, /**< Сохранить состояние реле. */
    CONTROL_RELAY_ON, /**< Включить реле. */
    CONTROL_RELAY_OFF /**< Выключить реле. */
} ControlRelayAction;

/* Коды fanReason в /api/status. Согласованы с web/app.js. */
typedef enum
{
    FAN_WAIT = 0, FAN_DISABLED = 1, FAN_EXHAUST = 2, FAN_COOLING = 3,
    FAN_LOW_TEMP = 4, FAN_TEMP_GAP = 5, FAN_DRYING = 6,
    FAN_NOT_DRIER = 7, FAN_HUMIDITY_GAP = 8, FAN_SENSOR_ERROR = 9,
    FAN_TESTING = 10, FAN_HEATING = 11, FAN_TIMED = 12
} FanReason;

/** Решение для исполнительных реле. */
typedef struct
{
    FanReason reason;
    ControlRelayAction fan; /**< Действие реле вентилятора. */
#ifdef APP_USE_HEAT
    ControlRelayAction heat; /**< Действие реле нагревателя. */
#endif
} ControlDecision;

/**
 * @brief Заменяет недопустимый режим безопасным.
 * @param mode Режим работы устройства.
 * @return Допустимый режим.
 */
TYPE_MODE ControlPolicy_NormalizeMode(TYPE_MODE mode);

/**
 * @brief Определяет действия реле по режиму и показаниям.
 * @param mode Режим работы устройства.
 * @param tempIn Внутренняя температура, 0,01 °C.
 * @param tempOut Наружная температура, 0,01 °C.
 * @param absHumidityIn Внутренняя абсолютная влажность, 0,01 г/м³.
 * @param absHumidityOut Наружная абсолютная влажность, 0,01 г/м³.
 * @param fanOn Текущее состояние соответствующего реле.
 * @param heatOn Признак включённого нагревателя.
 * @return Решение для вентилятора и нагревателя.
 */
ControlDecision ControlPolicy_Evaluate(TYPE_MODE mode, int16_t tempIn, int16_t tempOut,
                                       int16_t absHumidityIn, int16_t absHumidityOut,
                                       bool fanOn
#ifdef APP_USE_HEAT
                                       , bool heatOn
#endif
);

#endif
