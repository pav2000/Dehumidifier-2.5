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

/** Предоставляет синхронизацию часов по NTP и настройку DNS. */

#ifndef NETWORK_TIME_H
#define NETWORK_TIME_H

#include <stdint.h>
#include "../Lib/w5500/dns.h"

/**
 * @brief Сбрасывает расписание синхронизации времени.
 */
void Network_ResetNtpSchedule(void);
/**
 * @brief Передаёт рабочий буфер для DNS-запросов.
 * @param scratch Буфер данных для чтения или записи.
 */
void Network_InitNtpDns(uint8_t scratch[MAX_DNS_BUF_SIZE]);
/**
 * @brief Сбрасывает кэш адреса NTP-сервера.
 */
void Network_InvalidateNtpCache(void);
/**
 * @brief Обновляет DNS-сервер для разрешения имени NTP.
 * @param dns Адрес DNS-сервера или рабочий буфер DNS.
 */
void Network_SetNtpDns(const uint8_t dns[4]);

#endif
