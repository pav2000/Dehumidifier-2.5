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

/** Решение для исполнительных реле. */
typedef struct
{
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
