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

/** Предоставляет отложенное сохранение настроек и перезагрузку. */

#ifndef PERSISTENCE_H
#define PERSISTENCE_H

#include <stdbool.h>
#include <stdint.h>

/**
 * @brief Обслуживает сохранение настроек и запрос перезагрузки.
 * @param now Монотонная метка времени, мс.
 * @param uptimeSeconds Время работы устройства, с.
 * @return true, если инициирована перезагрузка.
 */
bool Persistence_Poll(uint32_t now, uint32_t uptimeSeconds);
/**
 * @brief Проверяет наличие несохранённых настроек.
 * @return true, если сохранение ожидается.
 */
bool Persistence_SavePending(void);
/**
 * @brief Проверяет состояние ошибки сохранения.
 * @return true при ошибке.
 */
bool Persistence_SaveFailed(void);
/**
 * @brief Проверяет отказ подготовки перезагрузки.
 * @return true при отказе.
 */
bool Persistence_RebootFailed(void);
/**
 * @brief Сбрасывает признак отказа перезагрузки.
 */
void Persistence_ClearRebootFailure(void);

#endif
