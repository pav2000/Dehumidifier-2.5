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

/** Определяет действия реле по режиму и показаниям датчиков. */

#include "control_policy.h"
#include "control.h"

/** Пороги выбранного режима. */
typedef struct
{
    uint16_t temperature; /**< Порог температуры, 0,01 °C. */
    uint16_t difference; /**< Порог влажности, 0,01 г/м³. */
} ModeThresholds;

static const ModeThresholds s_thresholds[APP_NUM_SETTING] = {
    [BLOCK_OFF] = {255, 255},
    [HOOD_ON] = {0, 0},
    [COOLING] = {1000, 500},
    [DEHUMIDIFIER_T3_H3] = {300, 30},
    [DEHUMIDIFIER_T3_H6] = {300, 60},
    [DEHUMIDIFIER_T4_H4] = {400, 40},
    [DEHUMIDIFIER_T4_H8] = {400, 80},
    [DEHUMIDIFIER_T5_H8] = {500, 80},
}; /**< Пороги температуры и влажности по режимам. */

/**
 * @brief Заменяет недопустимый режим безопасным.
 * @param mode Режим работы устройства.
 * @return Допустимый режим.
 */
TYPE_MODE ControlPolicy_NormalizeMode(TYPE_MODE mode)
{
    return (unsigned)mode < APP_NUM_SETTING ? mode : BLOCK_OFF;
}

/**
 * @brief Возвращает пороги выбранного режима.
 * @param mode Режим работы устройства.
 * @param temperature Выход для температурного порога, 0,01 °C.
 * @param difference Выход для порога разности влажности, 0,01 г/м³.
 */
void Control_ModeThresholds(TYPE_MODE mode, uint16_t *temperature, uint16_t *difference)
{
    const ModeThresholds *thresholds = &s_thresholds[ControlPolicy_NormalizeMode(mode)];
    *temperature = thresholds->temperature;
    *difference = thresholds->difference;
}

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
)
{
    ControlDecision decision = { .fan = CONTROL_RELAY_KEEP };
    const ModeThresholds *thresholds = &s_thresholds[mode];
#ifdef APP_USE_HEAT
    /* При низкой температуре нагрев имеет приоритет над вентиляцией. */
    if (tempIn <= APP_TEMP_LOW)
    {
        decision.fan = CONTROL_RELAY_OFF;
        decision.reason = FAN_HEATING;
        decision.heat = CONTROL_RELAY_ON;
        return decision;
    }
    /* Гистерезис предотвращает частое переключение нагревателя. */
    if (heatOn && tempIn > APP_TEMP_LOW + APP_dT_OFF)
    {
        decision.heat = CONTROL_RELAY_OFF;
    }
#endif

    if (mode == HOOD_ON)
    {
        decision.reason = FAN_EXHAUST;
        if (!fanOn) { decision.fan = CONTROL_RELAY_ON; }
    }
    /* Охлаждение включается при достаточном перепаде температур. */
    else if (mode == COOLING)
    {
        if (!fanOn && tempIn <= (int16_t)thresholds->temperature)
        {
            decision.reason = FAN_LOW_TEMP;
        }
        else if (tempIn - tempOut <= (fanOn ? 0 : (int16_t)thresholds->difference))
        {
            decision.reason = FAN_TEMP_GAP;
            if (fanOn) { decision.fan = CONTROL_RELAY_OFF; }
        }
        else
        {
            decision.reason = FAN_COOLING;
            if (!fanOn) { decision.fan = CONTROL_RELAY_ON; }
        }
    }
    else
    {
        /* При равенстве порогу запуска ждём, при равенстве порогу остановки продолжаем. */
        int32_t gap = (int32_t)absHumidityIn - absHumidityOut;
        if (tempIn <= (int16_t)thresholds->temperature) { decision.reason = FAN_LOW_TEMP; }
        else if (gap <= 0) { decision.reason = FAN_NOT_DRIER; }
        else if (fanOn ? gap < APP_dH_OFF : gap <= thresholds->difference)
        {
            decision.reason = FAN_HUMIDITY_GAP;
        }
        else { decision.reason = FAN_DRYING; }

        if (fanOn && decision.reason != FAN_DRYING) { decision.fan = CONTROL_RELAY_OFF; }
        if (!fanOn && decision.reason == FAN_DRYING) { decision.fan = CONTROL_RELAY_ON; }
    }
    return decision;
}
