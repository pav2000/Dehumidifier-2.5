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

/** Предоставляет запуск и обслуживание сетевых служб устройства. */

#ifndef NETWORK_H
#define NETWORK_H

#include <stdint.h>
#include <stdbool.h>
#include "app_diag.h"

#ifdef __cplusplus
extern "C" {
#endif

extern const uint8_t NetworkMac[6]; /**< MAC-адрес сетевого интерфейса. */

/**
 * @brief Инициализирует сеть и HTTP-сервер.
 */
void Network_Init(void);

/**
 * @brief Проверяет наличие Ethernet-соединения.
 * @return true при наличии связи.
 */
bool Network_CheckLink(void);
/**
 * @brief Проверяет ожидание начального сетевого адреса.
 * @return true, если адрес ещё не получен.
 */
bool Network_InitialAddressPending(void);

/**
 * @brief Копирует локальный IPv4-адрес.
 * @param ip IPv4-адрес из четырёх октетов.
 */
void Network_GetLocalIp(uint8_t ip[4]);
/**
 * @brief Копирует адрес шлюза.
 * @param gateway Буфер IPv4-адреса шлюза.
 */
void Network_GetLocalGateway(uint8_t gateway[4]);

/**
 * @brief Обслуживает сетевые службы и веб-сервер.
 * @return true, если есть активная передача файла.
 */
bool Network_WebServerPoll(void);

/**
 * @brief Запрашивает и устанавливает сетевое время.
 * @return true при успешной синхронизации.
 */
bool Network_SyncNtp(void);
/**
 * @brief Запрашивает синхронизацию с подробным результатом.
 * @return Диагностический код результата.
 */
AppDiagCode Network_SyncNtpStatus(void);

/**
 * @brief Проверяет расписание и запускает синхронизацию.
 * @param result Выход для результата операции.
 * @return true, если выполнена попытка.
 */
bool Network_PollNtp(AppDiagCode *result);

#ifdef __cplusplus
}
#endif

#endif
