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

/** Предоставляет обновление экрана состояния устройства. */

#ifndef TFT_SCREEN_H
#define TFT_SCREEN_H

#include "app_config.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Инициализирует дисплей и сбрасывает кэш отрисовки.
 */
void TftScreen_Init(void);

/**
 * @brief Рисует ход самотестирования на экране.
 * @param hasErrors Выход для признака обнаруженной ошибки.
 * @return true после завершения проверок.
 */
bool TftScreen_UpdateStartup(bool *hasErrors);

/**
 * @brief Обновляет изменившиеся поля основного экрана.
 * @param status Снимок состояния для отображения.
 * @param ip IPv4-адрес из четырёх октетов.
 * @param mac MAC-адрес интерфейса.
 * @return true при обновлении экрана.
 */
bool TftScreen_Update(const AppStatus *status, const uint8_t ip[4], const uint8_t mac[6]);

/** Обновляет полосу загрузки на основном экране по тактам за интервал. */
void TftScreen_UpdateCpuLoad(uint32_t totalCycles, uint32_t idleCycles);

#ifdef __cplusplus
}
#endif

#endif
