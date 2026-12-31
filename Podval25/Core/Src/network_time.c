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

/** Разрешает имя NTP-сервера и синхронизирует часы. */

#include <string.h>
#include "network.h"
#include "network_time.h"
#include "network_ethernet.h"
#include "app_config.h"
#include "main.h"
#include "rtc_time.h"
#include "str_utils.h"
#include "../Lib/w5500/socket.h"

#define NTP_SOCK       5
#define DNS_SOCK       6
#define NTP_LOCAL_PORT 8888

static uint8_t s_dnsServer[4]; /**< IPv4-адрес DNS-сервера для NTP. */
static bool s_ntpCacheValid; /**< Признак действительности кэша NTP. */
static uint32_t s_ntpCachedTick, s_ntpCachedLifetime; /**< Метка заполнения кэша NTP, мс. Срок действия кэша NTP, мс. */
/** Параметры синхронизации NTP. */
typedef struct
{
    char name[sizeof(setting.ntpServer)]; /**< Имя или адрес NTP-сервера. */
    int16_t timezoneMinutes; /**< Смещение часового пояса, мин. */
    bool enabled; /**< Признак разрешённой синхронизации. */
} NtpConfig;
static NtpConfig s_ntpScheduledConfig; /**< Параметры запланированной синхронизации. */
static uint32_t s_ntpFinishedTick, s_ntpWait, s_ntpBackoff; /**< Метка завершения синхронизации, мс. Интервал до следующей синхронизации, мс. Задержка повторной попытки NTP, мс. */

#define NTP_RETRY_INITIAL_MS 30000U
#define NTP_RETRY_MAX_MS    900000U
#define NTP_SYNC_PERIOD_MS 86400000U
static uint8_t s_ntpCachedIp[4]; /**< Кэшированный IPv4-адрес NTP-сервера. */
static uint8_t s_ntpCachedDns[4]; /**< DNS-сервер, использованный при заполнении кэша. */
static char s_ntpCachedName[64]; /**< Имя NTP-сервера в кэше. */
static AppDiagObservation s_dnsObservation; /**< Состояние регистрации результатов DNS. */

/**
 * @brief Сбрасывает расписание синхронизации времени.
 */
void Network_ResetNtpSchedule(void)
{
    s_ntpScheduledConfig.enabled = false;
}

/**
 * @brief Передаёт рабочий буфер для DNS-запросов.
 * @param scratch Буфер данных для чтения или записи.
 */
void Network_InitNtpDns(uint8_t scratch[MAX_DNS_BUF_SIZE])
{
    DNS_init(DNS_SOCK, scratch);
}

/**
 * @brief Сбрасывает кэш адреса NTP-сервера.
 */
void Network_InvalidateNtpCache(void)
{
    s_ntpCacheValid = false;
}

/**
 * @brief Обновляет DNS-сервер для разрешения имени NTP.
 * @param dns Адрес DNS-сервера или рабочий буфер DNS.
 */
void Network_SetNtpDns(const uint8_t dns[4])
{
    memcpy(s_dnsServer, dns, sizeof(s_dnsServer));
    Network_InvalidateNtpCache();
}

#define NTP_PACKET_SIZE 48
static uint8_t s_ntpBuf[NTP_PACKET_SIZE]; /**< Буфер пакета NTP. */

/**
 * @brief Отправляет запрос времени по UDP.
 * @param sock Номер аппаратного сокета W5500.
 * @param addr IPv4-адрес из четырёх октетов.
 * @return Результат отправки.
 */
static int32_t Network_SendNtpPacket(uint8_t sock, const uint8_t addr[4])
{
    memset(s_ntpBuf, 0, NTP_PACKET_SIZE);
    s_ntpBuf[0] = 0b11100011;
    s_ntpBuf[1] = 0;
    s_ntpBuf[2] = 6;
    s_ntpBuf[3] = 0xEC;
    s_ntpBuf[12] = 49;
    s_ntpBuf[13] = 0x4E;
    s_ntpBuf[14] = 49;
    s_ntpBuf[15] = 52;
    return sendto(sock, s_ntpBuf, NTP_PACKET_SIZE, (uint8_t *)addr, 123);
}

/**
 * @brief Регистрирует результат синхронизации.
 * @param code Диагностический код результата.
 * @param detail Дополнительные данные диагностического события.
 * @return Переданный диагностический код.
 */
static AppDiagCode Network_NtpResult(AppDiagCode code, uint32_t detail)
{
    static AppDiagObservation ntp;
    AppDiag_Observe(&ntp, APP_DIAG_EVENT_NTP_RESULT, code, detail);
    if (code == APP_DIAG_OK) { FLAG_NTP_OK; }
    else { FLAG_NTP_ERR; }
    return code;
}

/**
 * @brief Разрешает имя NTP-сервера в IPv4-адрес.
 * @param name Имя файла, поля или сервера.
 * @param address Выход для IPv4-адреса NTP.
 * @return Диагностический код результата.
 */
static AppDiagCode Network_ResolveNtp(const char *name, uint8_t address[4])
{
    if (AppParseIpAddress(name, '.', address)) return APP_DIAG_OK;

    if (s_ntpCacheValid && HAL_GetTick() - s_ntpCachedTick < s_ntpCachedLifetime &&
        strcmp(s_ntpCachedName, name) == 0 &&
        memcmp(s_ntpCachedDns, s_dnsServer, sizeof(s_dnsServer)) == 0)
    {
        memcpy(address, s_ntpCachedIp, sizeof(s_ntpCachedIp));
        return APP_DIAG_OK;
    }

    if (Network_PackBytes(s_dnsServer) == 0U || Network_PackBytes(s_dnsServer) == UINT32_MAX)
    {
        s_ntpCacheValid = false;
        AppDiag_Observe(&s_dnsObservation, APP_DIAG_EVENT_DNS_RESULT,
                        APP_DIAG_DNS_FAIL, 0U);
        return APP_DIAG_DNS_FAIL;
    }

    uint8_t resolved[4] = {0};
    uint32_t ttl;
    int8_t result = DNS_run(s_dnsServer, name, resolved, &ttl);
    if (result != 1 || Network_PackBytes(resolved) == 0U ||
        Network_PackBytes(resolved) == UINT32_MAX)
    {
        s_ntpCacheValid = false;
        AppDiag_Observe(&s_dnsObservation, APP_DIAG_EVENT_DNS_RESULT,
                        APP_DIAG_DNS_FAIL, (uint32_t)(uint8_t)result);
        return APP_DIAG_DNS_FAIL;
    }

    strcpy(s_ntpCachedName, name);
    memcpy(s_ntpCachedDns, s_dnsServer, sizeof(s_ntpCachedDns));
    memcpy(s_ntpCachedIp, resolved, sizeof(s_ntpCachedIp));
    memcpy(address, resolved, sizeof(resolved));
    s_ntpCachedTick = HAL_GetTick();
    const uint32_t maxCacheSeconds = 86400U;
    s_ntpCachedLifetime = (ttl > maxCacheSeconds ? maxCacheSeconds : ttl) * 1000U;
    s_ntpCacheValid = ttl != 0U;
    AppDiag_Observe(&s_dnsObservation, APP_DIAG_EVENT_DNS_RESULT,
                    APP_DIAG_OK, Network_PackBytes(resolved));
    return APP_DIAG_OK;
}

/**
 * @brief Запрашивает и устанавливает сетевое время.
 * @return true при успешной синхронизации.
 */
bool Network_SyncNtp(void)
{
    return Network_SyncNtpStatus() == APP_DIAG_OK;
}

/**
 * @brief Копирует параметры синхронизации.
 * @return Снимок параметров NTP.
 */
static NtpConfig Network_NtpConfig(void)
{
    NtpConfig config;
    uint32_t irqState = __get_PRIMASK();
    __disable_irq();
    memcpy(config.name, setting.ntpServer, sizeof(config.name));
    config.timezoneMinutes = setting.timezoneMinutes;
    config.enabled = APP_GETBIT(setting.flag, fNTP);
    __set_PRIMASK(irqState);
    config.name[sizeof(config.name) - 1U] = '\0';
    return config;
}

/**
 * @brief Сравнивает параметры синхронизации.
 * @param a Первое или второе сравниваемое значение.
 * @param b Первое или второе сравниваемое значение.
 * @return true при совпадении.
 */
static bool SameNtpConfig(const NtpConfig *a, const NtpConfig *b)
{
    return a->enabled == b->enabled && a->timezoneMinutes == b->timezoneMinutes &&
           strcmp(a->name, b->name) == 0;
}

/**
 * @brief Синхронизирует часы с заданным NTP-сервером.
 * @param config Указатель на настройки устройства.
 * @return Диагностический код результата.
 */
static AppDiagCode SyncNtp(const NtpConfig *config)
{
    uint32_t beginWait;
    uint8_t srcIp[4] = {0};
    uint8_t ntpIp[4];
    uint16_t srcPort = 0;

    AppDiagCode resolveCode = Network_ResolveNtp(config->name, ntpIp);
    if (resolveCode != APP_DIAG_OK) return Network_NtpResult(resolveCode, 0);


    if (getSn_SR(NTP_SOCK) == SOCK_CLOSED)
    {
        int8_t opened = socket(NTP_SOCK, Sn_MR_UDP, NTP_LOCAL_PORT, SF_IO_NONBLOCK);
        if (opened != NTP_SOCK) return Network_NtpResult(APP_DIAG_NET_SOCKET, (uint32_t)opened);
    }

    /* Удаляем запоздавшие пакеты перед новым запросом. */
    beginWait = HAL_GetTick();
    while (getSn_RX_RSR(NTP_SOCK) > 0 && HAL_GetTick() - beginWait < 1500U)
    {
        if (recvfrom(NTP_SOCK, s_ntpBuf, NTP_PACKET_SIZE, srcIp, &srcPort) <= 0) break;
    }

    int32_t sent = Network_SendNtpPacket(NTP_SOCK, ntpIp);
    if (sent != NTP_PACKET_SIZE) return Network_NtpResult(APP_DIAG_NET_TX, (uint32_t)sent);

    beginWait = HAL_GetTick();
    while ((HAL_GetTick() - beginWait) < 1500U)
    {
        if (getSn_RX_RSR(NTP_SOCK) >= NTP_PACKET_SIZE)
        {
            int32_t n = recvfrom(NTP_SOCK, s_ntpBuf, NTP_PACKET_SIZE, srcIp, &srcPort);
            if (n >= NTP_PACKET_SIZE && srcPort == 123 &&
                memcmp(srcIp, ntpIp, sizeof(srcIp)) == 0)
            {
                uint32_t highWord = ((uint32_t)s_ntpBuf[40] << 8) | s_ntpBuf[41];
                uint32_t lowWord  = ((uint32_t)s_ntpBuf[42] << 8) | s_ntpBuf[43];
                /* Переводим эпоху NTP в местное время с заданным смещением. */
                uint32_t secsSince1900 = (highWord << 16) | lowWord;
                const uint32_t seventyYears = 2208988800UL;
                uint32_t epoch = secsSince1900 - seventyYears + (int32_t)config->timezoneMinutes * 60;
                if ((s_ntpBuf[0] & 0xC0U) == 0xC0U || (s_ntpBuf[0] & 7U) != 4U ||
                    s_ntpBuf[1] == 0U || s_ntpBuf[1] > 15U ||
                    secsSince1900 == 0U || epoch < 946684800UL || epoch >= 4102444800UL)
                {
                    return Network_NtpResult(APP_DIAG_NTP_REPLY, 0);
                }

                /* Не применяем ответ, если параметры NTP изменились во время запроса. */
                NtpConfig current = Network_NtpConfig();
                if (!SameNtpConfig(config, &current))
                {
                    return Network_NtpResult(APP_DIAG_NTP_CONFIG_CHANGED, 0);
                }
                bool stored = AppRtc_SetLocalUnixTime(epoch);
                return Network_NtpResult(stored ? APP_DIAG_OK : APP_DIAG_RTC_IO, 0);
            }
        }
        _delay(5);
    }

    return Network_NtpResult(APP_DIAG_NTP_TIMEOUT, 0);
}

/**
 * @brief Запрашивает синхронизацию с подробным результатом.
 * @return Диагностический код результата.
 */
AppDiagCode Network_SyncNtpStatus(void)
{
    if (!Network_CheckLink()) { return APP_DIAG_LINK_DOWN; }
    NtpConfig config = Network_NtpConfig();
    return SyncNtp(&config);
}

/**
 * @brief Проверяет расписание и запускает синхронизацию.
 * @param result Выход для результата операции.
 * @return true, если выполнена попытка.
 */
bool Network_PollNtp(AppDiagCode *result)
{
    NtpConfig config = Network_NtpConfig();
    if (!config.enabled || !Network_CheckLink())
    {

        Network_ResetNtpSchedule();
        return false;
    }
    if (!SameNtpConfig(&s_ntpScheduledConfig, &config))
    {
        s_ntpScheduledConfig = config;
        s_ntpBackoff = NTP_RETRY_INITIAL_MS;
    }
    else if (HAL_GetTick() - s_ntpFinishedTick < s_ntpWait)
    {
        return false;
    }

    *result = SyncNtp(&config);
    s_ntpFinishedTick = HAL_GetTick();
    if (*result == APP_DIAG_OK)
    {
        s_ntpWait = NTP_SYNC_PERIOD_MS;
        s_ntpBackoff = NTP_RETRY_INITIAL_MS;
    }
    else
    {
        s_ntpWait = s_ntpBackoff;
        /* Увеличиваем задержку повторов до установленного предела. */
        s_ntpBackoff *= 2U;
        if (s_ntpBackoff > NTP_RETRY_MAX_MS) { s_ntpBackoff = NTP_RETRY_MAX_MS; }
    }
    return true;
}
