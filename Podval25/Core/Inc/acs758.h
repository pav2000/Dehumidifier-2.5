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

/** Интерфейс измерителя действующего тока и его диагностики. */
#ifndef ACS758_H
#define ACS758_H
#include "app_config.h"

/** Снимок измерения и накопленных ошибок. */
typedef struct
{
    uint32_t seq;      /**< Номер завершённой серии, включая отбракованные. */
    uint32_t tick;     /**< Время окончания серии, мс. */
    uint32_t rejected; /**< Число отбракованных серий. */
    uint32_t gaps;     /**< Число слишком длинных интервалов между отсчётами. */
    uint16_t zero10;   /**< Динамический ноль, 0,1 мВ. */
    uint16_t rms;      /**< Действующий ток, мА. */
    uint16_t noise;    /**< Фон при выключенном вентиляторе, мА. */
    uint16_t spikes;   /**< Исправленные выбросы в серии. */
    uint16_t before10; /**< Ноль перед пуском, 0,1 мВ. Ноль при отсутствии свежей серии. */
    bool fan;          /**< Реле вентилятора включено. */
    bool automatic;    /**< Для управления выбран RMS. */
    bool valid;        /**< Достоверная серия в текущем состоянии реле. */
    bool ready;        /**< Накоплено 16 фоновых измерений. */
} AcsDiagnostic;

/** @brief Запускает измерение. @return true после калибровки ADC2. */
bool AcsStart(void);
/** @brief Исключает данные, полученные до изменения состояния реле. */
void AcsRelayChanged(void);
/** @brief Обновляет результат для задачи управления. */
void AcsPublish(void);
/**
 * @brief Копирует последний результат и проверяет его возраст.
 * @param out Приёмник снимка.
 */
void Control_ReadAcsDiagnostic(AcsDiagnostic *out);
#ifdef ACS_HOST_TEST
/** @brief Подаёт отсчёт в обработчик на стенде. @param raw Код АЦП. @param cycles Такты ядра. */
void AcsSample(int raw, uint32_t cycles);
#endif
#endif
