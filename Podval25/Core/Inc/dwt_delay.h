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

/** Предоставляет микросекундные интервалы на основе счётчика тактов ядра. */

#ifndef DWT_DELAY_H
#define DWT_DELAY_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Включает счётчик тактов ядра для измерения времени.
 */
void DWT_Init(void);

/**
 * @brief Читает время по счётчику ядра.
 * @return Время в микросекундах.
 */
uint32_t DWT_Micros(void);
/**
 * @brief Читает счётчик тактов ядра.
 * @return Текущее число тактов.
 */
uint32_t DWT_Cycles(void);
/**
 * @brief Вычисляет интервал с учётом переполнения счётчика.
 * @param startCycles Начальная отметка счётчика тактов.
 * @return Интервал, мкс.
 */
uint32_t DWT_ElapsedUs(uint32_t startCycles);

/**
 * @brief Задерживает выполнение на заданное число микросекунд.
 * @param us Длительность, мкс.
 */
void DWT_DelayUs(uint32_t us);

#ifdef __cplusplus
}
#endif

#endif
