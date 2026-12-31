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

/** Предоставляет настройку Ethernet и обслуживание DHCP. */

#ifndef NETWORK_ETHERNET_H
#define NETWORK_ETHERNET_H

#include <stdbool.h>
#include <stdint.h>

#define HTTP_SOCK 0 /**< Первый аппаратный сокет HTTP. */
#define HTTP_SOCK_SECONDARY 1 /**< Второй аппаратный сокет HTTP. */
#define HTTP_PORT 80

/**
 * @brief Инициализирует W5500 и сетевые службы.
 * @param dnsScratch Адрес DNS-сервера или рабочий буфер DNS.
 */
void Network_EthernetInit(uint8_t *dnsScratch);
/**
 * @brief Проверяет готовность Ethernet.
 * @return true при готовности сети.
 */
bool Network_EthernetReady(void);
/**
 * @brief Проверяет наличие активной DHCP-аренды.
 * @return true при активной аренде.
 */
bool Network_DhcpActive(void);
/**
 * @brief Проверяет настройку DHCP.
 * @return true, если DHCP включён.
 */
bool Network_DhcpEnabled(void);
/**
 * @brief Продвигает получение и обновление DHCP-адреса.
 * @param now Монотонная метка времени, мс.
 */
void Network_PollDhcp(uint32_t now);

/**
 * @brief Задерживает выполнение на заданный интервал.
 * @param milliseconds Длительность задержки, мс.
 */
void _delay(int milliseconds);

/**
 * @brief Упаковывает четыре октета в 32-битное значение.
 * @param bytes Массив исходных байтов или слов.
 * @return Упакованный адрес.
 */
static inline uint32_t Network_PackBytes(const uint8_t bytes[4])
{
    return ((uint32_t)bytes[0] << 24) | ((uint32_t)bytes[1] << 16) |
           ((uint32_t)bytes[2] << 8) | bytes[3];
}

#endif
