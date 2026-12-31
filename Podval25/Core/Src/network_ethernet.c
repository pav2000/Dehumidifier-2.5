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

/** Настраивает W5500, обслуживает SPI и получает сетевые параметры. */

#include <string.h>
#include "network.h"
#include "network_ethernet.h"
#include "network_time.h"
#include "app_config.h"
#include "control.h"
#include "main.h"
#include "../Lib/w5500/dhcp.h"
#include "../Lib/w5500/socket.h"
#include "../Lib/w5500/wizchip_conf.h"
#include "../Lib/SpiBus/SpiBus.h"
#include "cmsis_os2.h"

#define DHCP_SOCK 7

/**
 * @brief Задерживает выполнение на заданный интервал.
 * @param t Температура в единицах вызывающего кода.
 */
void _delay(int t)
{
    if (osKernelGetState() == osKernelRunning) { osDelay((uint32_t)t); }
    else { HAL_Delay((uint32_t)t); }
}

const uint8_t NetworkMac[6] = {0x90, 0xA2, 0xDA, 0x00, 0x51, 0x00}; /**< MAC-адрес сетевого интерфейса. */

static uint8_t s_localIp[4] = {0, 0, 0, 0}; /**< Локальный IPv4-адрес. */
static uint8_t s_localGateway[4]; /**< IPv4-адрес шлюза. */
static bool s_dhcpActive; /**< Признак действующей DHCP-аренды. */
static bool s_dhcpEnabled, s_dhcpRunning; /**< Признак использования DHCP. Признак выполняющегося запроса DHCP. */
static uint32_t s_dhcpTick, s_dhcpStarted, s_dhcpRetryTick, s_dhcpRetryDelay; /**< Метка опроса DHCP, мс. Метка начала запроса DHCP, мс. Метка последнего повтора DHCP, мс. Интервал до повтора DHCP, мс. */
static uint32_t s_dhcpBackoff; /**< Интервал задержки после отказа DHCP, мс. */
enum { STARTUP_LINK_TIMEOUT_MS = 5000U };
static bool s_initialLinkPending;
static uint32_t s_initialLinkTick; /**< Метка начала ожидания связи, мс. */
static wiz_NetInfo s_staticConfig, s_activeConfig; /**< Настройки статического сетевого адреса. Действующие параметры сетевого интерфейса. */
static _Alignas(4) uint8_t s_dhcpBuffer[DHCP_PACKET_BUFFER_SIZE]; /**< Буфер пакетов DHCP. */
static bool s_networkUnavailable; /**< Признак недоступности сети. */
static int s_lastLink = -1; /**< Последнее состояние физического соединения. */

static bool w5500Selected; /**< Признак выбора W5500 на шине SPI. */
static uint8_t w5500PollStatus, w5500DmaStatus; /**< Результат опросного обмена SPI. Результат обмена SPI через DMA. */
static bool w5500DmaUsed; /**< Признак использования DMA для обмена. */
static AppDiagObservation s_spiSelect = { .seen = true }; /**< Состояние регистрации выбора W5500. */
static AppDiagObservation s_spiPoll = { .seen = true }; /**< Состояние регистрации опросного обмена SPI. */
static AppDiagObservation s_spiDma = { .seen = true }; /**< Состояние регистрации обмена SPI через DMA. */

/**
 * @brief Выбирает W5500 на шине SPI.
 */
static void W5500_CsSelect(void)
{
    w5500Selected = spiBusSelect(SPIDEV_W5500);
    AppDiag_Observe(&s_spiSelect, APP_DIAG_EVENT_SPI_SELECT,
                    w5500Selected ? APP_DIAG_OK : APP_DIAG_SPI_IO, SPIDEV_W5500);
    w5500PollStatus = SPIBUS_OK;
    w5500DmaStatus = SPIBUS_OK;
    w5500DmaUsed = false;
}

/**
 * @brief Снимает выбор W5500 на шине SPI.
 */
static void W5500_CsDeselect(void)
{
    if (!w5500Selected) return;
    spiBusDeselect(SPIDEV_W5500);
    AppDiag_Observe(&s_spiPoll, APP_DIAG_EVENT_SPI_POLL,
                    w5500PollStatus == SPIBUS_OK ? APP_DIAG_OK : APP_DIAG_SPI_IO,
                    w5500PollStatus);
    if (w5500DmaUsed)
    {
        AppDiag_Observe(&s_spiDma, APP_DIAG_EVENT_SPI_DMA,
                        w5500DmaStatus == SPIBUS_OK ? APP_DIAG_OK : APP_DIAG_SPI_IO,
                        w5500DmaStatus);
    }
}

/**
 * @brief Читает байт по SPI.
 * @return Прочитанный байт.
 */
static uint8_t W5500_SpiReadByte(void)
{
    uint8_t value = 0xff;
    if (w5500Selected && w5500PollStatus == SPIBUS_OK)
        w5500PollStatus = spiBusXfer(0xff, &value);
    return value;
}

/**
 * @brief Передаёт байт по SPI.
 * @param byte Обрабатываемое значение.
 */
static void W5500_SpiWriteByte(uint8_t byte)
{
    if (w5500Selected && w5500PollStatus == SPIBUS_OK)
        w5500PollStatus = spiBusXfer(byte, NULL);
}

/**
 * @brief Регистрирует результат пакетного обмена SPI.
 * @param status Код состояния операции.
 * @param length Число обрабатываемых элементов или байтов.
 * @return Код состояния обмена.
 */
static uint8_t W5500_RecordBurst(uint8_t status, uint16_t length)
{
    if (osKernelGetState() == osKernelRunning && length >= SPIBUS_DMA_MIN)
    {
        w5500DmaUsed = true;
        w5500DmaStatus = status;
    }
    else { w5500PollStatus = status; }
    return status;
}

/**
 * @brief Читает блок данных по SPI.
 * @param buffer Буфер данных для чтения или записи.
 * @param length Число обрабатываемых элементов или байтов.
 */
static void W5500_SpiReadBurst(uint8_t *buffer, uint16_t length)
{
    if (!w5500Selected || w5500PollStatus != SPIBUS_OK || w5500DmaStatus != SPIBUS_OK ||
        W5500_RecordBurst(spiBusRec(buffer, length), length) != SPIBUS_OK)
        memset(buffer, 0xff, length);
}

/**
 * @brief Передаёт блок данных по SPI.
 * @param buffer Буфер данных для чтения или записи.
 * @param length Число обрабатываемых элементов или байтов.
 */
static void W5500_SpiWriteBurst(uint8_t *buffer, uint16_t length)
{
    if (w5500Selected && w5500PollStatus == SPIBUS_OK && w5500DmaStatus == SPIBUS_OK)
        W5500_RecordBurst(spiBusSend(buffer, length), length);
}

/**
 * @brief Проверяет наличие Ethernet-соединения.
 * @return true при наличии связи.
 */
bool Network_CheckLink(void)
{
    if (s_networkUnavailable) return false;
    bool link = wizphy_getphylink() == PHY_LINK_ON;
    if (s_lastLink != link)
    {
        s_lastLink = link;
        Network_InvalidateNtpCache();
        AppDiag_Write(APP_DIAG_EVENT_NET_LINK, APP_DIAG_OK, link);
    }
    if (s_initialLinkPending && (link || HAL_GetTick() - s_initialLinkTick >= STARTUP_LINK_TIMEOUT_MS))
    {
        s_initialLinkPending = false;
        AppSelfTest_Update(APP_SELFTEST_ETHERNET, link ? APP_SELFTEST_OK : APP_SELFTEST_WARNING,
                           APP_DIAG_OK);
        if (!link && s_dhcpEnabled)
        {
            AppSelfTest_Update(APP_SELFTEST_IP, APP_SELFTEST_SKIPPED, APP_DIAG_OK);
        }
    }
    return link;
}

/**
 * @brief Проверяет ожидание начального сетевого адреса.
 * @return true, если адрес ещё не получен.
 */
bool Network_InitialAddressPending(void)
{
    return !s_networkUnavailable &&
           (s_initialLinkPending || (s_dhcpRunning && !s_dhcpActive));
}

/**
 * @brief Публикует сетевые параметры.
 * @param info Сетевые параметры интерфейса.
 */
static void Network_PublishAddress(const wiz_NetInfo *info)
{
    uint32_t irqState = __get_PRIMASK();
    __disable_irq();
    memcpy(s_localIp, info->ip, sizeof(s_localIp));
    memcpy(s_localGateway, info->gw, sizeof(s_localGateway));
    __set_PRIMASK(irqState);
    Network_SetNtpDns(info->dns);
    AppDiag_Write(APP_DIAG_EVENT_NET_SOURCE, APP_DIAG_OK,
                  s_dhcpActive ? APP_DIAG_NET_DHCP : APP_DIAG_NET_STATIC);
    AppDiag_Write(APP_DIAG_EVENT_NET_IP, APP_DIAG_OK, Network_PackBytes(info->ip));
    AppDiag_Write(APP_DIAG_EVENT_NET_MASK, APP_DIAG_OK, Network_PackBytes(info->sn));
    AppDiag_Write(APP_DIAG_EVENT_NET_GATEWAY, APP_DIAG_OK, Network_PackBytes(info->gw));
    AppDiag_Write(APP_DIAG_EVENT_NET_DNS, APP_DIAG_OK, Network_PackBytes(info->dns));
}

/**
 * @brief Применяет сетевой адрес и параметры маршрутизации.
 * @param info Сетевые параметры интерфейса.
 * @param leased Признак получения адреса по DHCP.
 */
static void Network_UseAddress(const wiz_NetInfo *info, bool leased)
{
    bool sourceChanged = s_dhcpActive != leased;
    bool addressChanged = memcmp(s_activeConfig.ip, info->ip, 4) != 0;
    bool changed = addressChanged || memcmp(s_activeConfig.sn, info->sn, 4) ||
                   memcmp(s_activeConfig.gw, info->gw, 4) || memcmp(s_activeConfig.dns, info->dns, 4);
    s_dhcpActive = leased;
    if (!changed && !sourceChanged) { return; }
    if (addressChanged) {
        close(HTTP_SOCK);
        close(HTTP_SOCK_SECONDARY);
    }
    s_activeConfig = *info;
    wizchip_setnetinfo(&s_activeConfig);
    Network_PublishAddress(info);
}

/**
 * @brief Обрабатывает отказ DHCP и планирует повтор.
 * @param now Монотонная метка времени, мс.
 * @param code Диагностический код результата.
 */
static void Network_DhcpFailed(uint32_t now, AppDiagCode code)
{
    DHCP_stop();
    s_dhcpRunning = false;
    s_dhcpRetryTick = now;
    s_dhcpRetryDelay = s_dhcpBackoff;
    if (s_dhcpBackoff < 8000U) { s_dhcpBackoff *= 2U; }
    AppDiag_Write(APP_DIAG_EVENT_NET_DHCP, code, 0);
    Network_UseAddress(&s_staticConfig, false);
    AppSelfTest_Update(APP_SELFTEST_IP, APP_SELFTEST_SKIPPED, APP_DIAG_OK);
}

/**
 * @brief Игнорирует уведомление DHCP без изменения состояния.
 */
static void Network_IgnoreDhcpCallback(void) {}

/**
 * @brief Продвигает получение и обновление DHCP-адреса.
 * @param now Монотонная метка времени, мс.
 */
void Network_PollDhcp(uint32_t now)
{
    if (!s_dhcpEnabled) { return; }
    if (s_dhcpRunning)
    {
        uint32_t seconds = (now - s_dhcpTick) / 1000U;
        s_dhcpTick += seconds * 1000U;
        DHCP_AdvanceTime(seconds);
        if (DHCP_LeaseExpired() || (!s_dhcpActive && now - s_dhcpStarted >= 8000U))
        {
            Network_DhcpFailed(now, APP_DIAG_DHCP_TIMEOUT);
            return;
        }
    }

    if (s_lastLink != 1) { return; }
    if (!s_dhcpRunning)
    {
        if (now - s_dhcpRetryTick < s_dhcpRetryDelay) { return; }
        DHCP_init(DHCP_SOCK, s_dhcpBuffer);
        s_dhcpTick = s_dhcpStarted = now;
        s_dhcpRunning = true;
    }

    uint8_t result = DHCP_run();
    if (result == DHCP_FAILED || result == DHCP_STOPPED)
    {
        Network_DhcpFailed(now, APP_DIAG_DHCP_FAILED);
    }
    else if (result == DHCP_IP_ASSIGN || result == DHCP_IP_CHANGED ||
             (result == DHCP_IP_LEASED && !s_dhcpActive))
    {
        wiz_NetInfo leased = s_staticConfig;
        leased.dhcp = NETINFO_DHCP;
        getIPfromDHCP(leased.ip);
        getSNfromDHCP(leased.sn);
        getGWfromDHCP(leased.gw);
        getDNSfromDHCP(leased.dns);
        uint32_t ip = Network_PackBytes(leased.ip);
        if (ip == 0U || ip == UINT32_MAX)
        {
            Network_DhcpFailed(now, APP_DIAG_NET_IP_INVALID);
            return;
        }
        if (Network_PackBytes(leased.dns) == 0U) { memcpy(leased.dns, s_staticConfig.dns, 4); }
        s_dhcpBackoff = 1000U;
        AppDiag_Write(APP_DIAG_EVENT_NET_DHCP, APP_DIAG_OK, 1);
        Network_UseAddress(&leased, true);
        AppSelfTest_Update(APP_SELFTEST_IP, APP_SELFTEST_OK, APP_DIAG_OK);
    }
}
/**
 * @brief Инициализирует W5500 и сетевые службы.
 * @param dnsScratch Адрес DNS-сервера или рабочий буфер DNS.
 */
void Network_EthernetInit(uint8_t *dnsScratch)
{
    AppSelfTest_Update(APP_SELFTEST_ETHERNET, APP_SELFTEST_RUNNING, APP_DIAG_OK);
    wiz_NetInfo netInfo;
    bool useDhcp = APP_GETBIT(setting.flag, fDHCP);
    AppDiag_Write(APP_DIAG_EVENT_NET_MODE, APP_DIAG_OK,
                  useDhcp ? APP_DIAG_NET_DHCP : APP_DIAG_NET_STATIC);
    s_lastLink = -1;
    s_initialLinkPending = false;
    Network_ResetNtpSchedule();
    s_dhcpActive = false;
    s_dhcpEnabled = useDhcp;
    s_dhcpRunning = false;
    s_dhcpRetryDelay = 0;
    s_dhcpRetryTick = HAL_GetTick();
    s_dhcpBackoff = 1000U;

    HAL_GPIO_WritePin(W5500_CS_GPIO_Port, W5500_CS_Pin, GPIO_PIN_SET);
    HAL_GPIO_WritePin(W5500_RST_GPIO_Port, W5500_RST_Pin, GPIO_PIN_RESET);
    HAL_Delay(50);
    HAL_GPIO_WritePin(W5500_RST_GPIO_Port, W5500_RST_Pin, GPIO_PIN_SET);
    HAL_Delay(50);

    reg_wizchip_cs_cbfunc(W5500_CsSelect, W5500_CsDeselect);
    reg_wizchip_spi_cbfunc(W5500_SpiReadByte, W5500_SpiWriteByte);
    reg_wizchip_spiburst_cbfunc(W5500_SpiReadBurst, W5500_SpiWriteBurst);

    uint8_t version = getVERSIONR();
    AppDiag_Write(APP_DIAG_EVENT_W5500_PROBE,
                  version == 0x04U ? APP_DIAG_OK : APP_DIAG_W5500_PROBE, version);
    s_networkUnavailable = version != 0x04U;
    if (s_networkUnavailable)
    {
        AppSelfTest_Update(APP_SELFTEST_ETHERNET, APP_SELFTEST_ERROR, APP_DIAG_W5500_PROBE);
        AppSelfTest_Update(APP_SELFTEST_IP, APP_SELFTEST_SKIPPED, APP_DIAG_OK);
        return;
    }

    /* W5500 выделяет по 16 КиБ отдельно для TX и RX. */
    uint8_t socketMemory[] = {8, 4, 1, 0, 0, 1, 1, 1};
    int8_t init = wizchip_init(socketMemory, socketMemory);
    for (uint8_t sock = 0; init == 0 && sock < sizeof(socketMemory); ++sock) {
        if (getSn_TXBUF_SIZE(sock) != socketMemory[sock] ||
            getSn_RXBUF_SIZE(sock) != socketMemory[sock])
            init = -1;
    }
    AppDiag_Write(APP_DIAG_EVENT_W5500_INIT,
                  init == 0 ? APP_DIAG_OK : APP_DIAG_W5500_INIT, (uint32_t)init);
    s_networkUnavailable = init != 0;
    if (s_networkUnavailable)
    {
        AppSelfTest_Update(APP_SELFTEST_ETHERNET, APP_SELFTEST_ERROR, APP_DIAG_W5500_INIT);
        AppSelfTest_Update(APP_SELFTEST_IP, APP_SELFTEST_SKIPPED, APP_DIAG_OK);
        return;
    }

    Network_InitNtpDns(dnsScratch);
    reg_dhcp_cbfunc(Network_IgnoreDhcpCallback, Network_IgnoreDhcpCallback, Network_IgnoreDhcpCallback);

    memcpy(netInfo.mac, NetworkMac, 6);
    memcpy(netInfo.ip,  setting.ip,      4);
    memcpy(netInfo.sn,  setting.mask,    4);
    memcpy(netInfo.gw,  setting.gateway, 4);
    memcpy(netInfo.dns, setting.dns,     4);
    netInfo.dhcp = NETINFO_STATIC;
    s_staticConfig = s_activeConfig = netInfo;
    wizchip_setnetinfo(&netInfo);
    if (APP_GETBIT(setting.flag, fBEEP)) { Control_Beep(200); } else { HAL_Delay(200); }

    AppSelfTest_Update(APP_SELFTEST_IP, APP_SELFTEST_RUNNING, APP_DIAG_OK);
    uint32_t ip = Network_PackBytes(netInfo.ip);
    bool valid = ip != 0U && ip != UINT32_MAX;
    if (!useDhcp)
    {
        AppSelfTest_Update(APP_SELFTEST_IP, valid ? APP_SELFTEST_OK : APP_SELFTEST_ERROR,
                           valid ? APP_DIAG_OK : APP_DIAG_NET_IP_INVALID);
    }

    s_initialLinkTick = HAL_GetTick();
    s_initialLinkPending = true;
    if (Network_CheckLink() && useDhcp) { Network_PollDhcp(HAL_GetTick()); }
    if (!s_dhcpActive) { Network_PublishAddress(&netInfo); }
    AppDiag_Write(APP_DIAG_EVENT_NET_MAC_HIGH, APP_DIAG_OK, Network_PackBytes(netInfo.mac));
    AppDiag_Write(APP_DIAG_EVENT_NET_MAC_LOW, APP_DIAG_OK,
                  ((uint32_t)netInfo.mac[4] << 8) | netInfo.mac[5]);
    AppDiag_Write(APP_DIAG_EVENT_NET_HTTP_PORT, APP_DIAG_OK, HTTP_PORT);
    AppDiag_Write(APP_DIAG_EVENT_NET_NTP, APP_DIAG_OK,
                  APP_GETBIT(setting.flag, fNTP) ? (uint32_t)strlen(setting.ntpServer) : 0U);

}

/**
 * @brief Копирует локальный IPv4-адрес.
 * @param ip IPv4-адрес из четырёх октетов.
 */
void Network_GetLocalIp(uint8_t ip[4])
{
    memcpy(ip, s_localIp, 4);
}

/**
 * @brief Копирует адрес шлюза.
 * @param gateway Буфер IPv4-адреса шлюза.
 */
void Network_GetLocalGateway(uint8_t gateway[4])
{
    memcpy(gateway, s_localGateway, 4);
}

/**
 * @brief Проверяет готовность Ethernet.
 * @return true при готовности сети.
 */
bool Network_EthernetReady(void)
{
    return !s_networkUnavailable;
}

/**
 * @brief Проверяет наличие активной DHCP-аренды.
 * @return true при активной аренде.
 */
bool Network_DhcpActive(void)
{
    return s_dhcpActive;
}

/**
 * @brief Проверяет настройку DHCP.
 * @return true, если DHCP включён.
 */
bool Network_DhcpEnabled(void)
{
    return s_dhcpEnabled;
}
