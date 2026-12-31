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

/** Запускает сетевые службы и обслуживает веб-сервер. */

#include "network.h"
#include "network_ethernet.h"
#include "network_time.h"
#include "http_internal.h"
#include "persistence.h"
#include "web_install.h"
#include "main.h"

static uint32_t s_uptimeSeconds; /**< Время работы сетевой службы, с. */

/**
 * @brief Инициализирует сеть и HTTP-сервер.
 */
void Network_Init(void)
{
    Http_Init();
    _Static_assert(HTTP_UPLOAD_CHUNK >= MAX_DNS_BUF_SIZE, "DNS scratch capacity");
    Network_EthernetInit((uint8_t *)Http_UploadScratch());
}

/**
 * @brief Обслуживает сетевые службы и веб-сервер.
 * @return true, если есть активная HTTP-передача файла.
 */
bool Network_WebServerPoll(void)
{
    static uint32_t lastTick;
    uint32_t now = HAL_GetTick();
    uint32_t seconds = (now - lastTick) / 1000U;
    s_uptimeSeconds += seconds;
    lastTick += seconds * 1000U;
    WebInstall_Poll(now);
    if (Persistence_Poll(now, s_uptimeSeconds)) return false;

    if (!Network_EthernetReady()) return false;
    bool fileActive = Http_Poll(s_uptimeSeconds);
    Network_PollDhcp(HAL_GetTick());
    return fileActive;
}
