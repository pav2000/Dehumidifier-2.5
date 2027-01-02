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

/** Обрабатывает JSON-запросы состояния, истории и настроек. */

#include <string.h>
#include "../Lib/EmbeddedLib/printf.h"
#include "../Lib/SerialFlash/serial_flash_c.h"
#include "http_internal.h"
#include "network.h"
#include "network_ethernet.h"
#include "app_diag.h"
#include "control.h"
#include "flash_settings.h"
#include "persistence.h"
#include "str_utils.h"
#include "web_install.h"

/**
 * @brief Отправляет заголовки JSON-ответа.
 * @param sock Номер аппаратного сокета W5500.
 */
static void Http_JsonHeader(uint8_t sock)
{
    Http_Print(sock, "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n"
                     "Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n");
}

/**
 * @brief Форматирует запись диагностики для JSON-ответа.
 * @param reader Состояние обхода журнала.
 * @param record Указатель на диагностическую запись.
 * @param out Буфер результата.
 * @param capacity Размер буфера в байтах.
 * @return Число байтов результата.
 */
static size_t Http_DiagLine(AppDiagReader *reader, const AppDiagRecord *record,
                            char *out, size_t capacity)
{
    if (record->event == APP_DIAG_EVENT_NET_MAC_HIGH)
    {
        AppDiagReader lookahead = *reader;
        AppDiagRecord tail;
        if (AppDiag_ReadNext(&lookahead, &tail) && lookahead.position == reader->position + 1U &&
            tail.event == APP_DIAG_EVENT_NET_MAC_LOW)
        {
            uint32_t high = record->parameter;
            uint32_t low = tail.parameter;
            int size = snprintf_(out, capacity, "NET MAC %02X:%02X:%02X:%02X:%02X:%02X\n",
                                (unsigned)(high >> 24), (unsigned)((high >> 16) & 255U),
                                (unsigned)((high >> 8) & 255U), (unsigned)(high & 255U),
                                (unsigned)((low >> 8) & 255U), (unsigned)(low & 255U));
            *reader = lookahead;
            return size > 0 && (size_t)size < capacity ? (size_t)size : 0;
        }
    }
    return AppDiag_Format(record, out, capacity);
}

/* Keep handler frames separate so the dispatcher does not reserve the largest one for every route. */
/**
 * @brief Передаёт журнал диагностики клиенту.
 * @param sock Номер аппаратного сокета W5500.
 */
static AppDiagReader s_diagStart[2];

static void Http_RenderDiag(uint8_t sock)
{
    AppDiagReader reader = s_diagStart[sock];
    Http_Text(sock, "200 OK", "");
    char *buffer = Http_UploadScratch();
    size_t used = 0;
    AppDiagRecord record;
    while (reader.position != reader.end)
    {
        uint32_t position = reader.position;
        if (!AppDiag_ReadNext(&reader, &record) || reader.position != position + 1U) {
            Http_AbortStream();
            return;
        }
        if (HTTP_UPLOAD_CHUNK - used < 96U)
        {
            if (!Http_Send(sock, buffer, (uint16_t)used)) return;
            used = 0;
        }
        used += Http_DiagLine(&reader, &record, buffer + used, HTTP_UPLOAD_CHUNK - used);
    }
    if (used) Http_Send(sock, buffer, (uint16_t)used);
}

static void Http_DiagRead(uint8_t sock)
{
    s_diagStart[sock] = AppDiag_BeginRead();
    Http_Stream(sock, Http_RenderDiag);
}
/**
 * @brief Обрабатывает запрос очистки журнала.
 * @param sock Номер аппаратного сокета W5500.
 * @param request Данные HTTP-запроса.
 */
static void Http_DiagClear(uint8_t sock, const HttpRequest *request)
{
    if (!request->diagClearContent)
    {
        Http_Text(sock, "415 Unsupported Media Type", "");
        return;
    }
    if (request->hasLength && request->length)
    {
        Http_Text(sock, "400 Bad Request", "");
        return;
    }
    AppDiag_Clear();
    Http_Print(sock, "HTTP/1.1 204 No Content\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n");
}

/**
 * @brief Отправляет состояние устройства в формате JSON.
 * @param sock Номер аппаратного сокета W5500.
 * @param uptimeSeconds Время работы устройства, с.
 */
static __attribute__((noinline)) void Http_ApiStatus(uint8_t sock, uint32_t uptimeSeconds)
{
    AppStatus status;
    AppState_ReadStatus(&status);
    char ip[16], gateway[16], mac[18];
    uint8_t localIp[4], localGateway[4];
    Network_GetLocalIp(localIp);
    Network_GetLocalGateway(localGateway);
    snprintf_(mac, sizeof(mac), "%02X:%02X:%02X:%02X:%02X:%02X",
             NetworkMac[0], NetworkMac[1], NetworkMac[2], NetworkMac[3], NetworkMac[4], NetworkMac[5]);
    type_setting_eeprom config;
    AppState_CopySettings(&config);
    AppRuntimeStorage runtime = FlashSettings_RuntimeStorage();
    int used = snprintf_(httpWorkspace.text, sizeof(httpWorkspace.text),
             "{\"firmware\":%d,\"flashBytes\":%lu,\"uptimeSeconds\":%lu,"
             "\"ip\":\"%s\",\"gateway\":\"%s\",\"mac\":\"%s\",\"dhcpActive\":%u,\"dhcpEnabled\":%u,"
             "\"link\":%u,\"mode\":%u,\"fan\":%u,\"fanOk\":%u,\"current\":%u,\"currentValid\":%u,\"offset\":%u,"
             "\"rtcReadable\":%u,\"clockValid\":%u,\"hour\":%u,\"minute\":%u,\"autoUpdate\":%u,\"fanReason\":%u,\"ventilationSeconds\":%lu,",
             APP_VERSION, (unsigned long)Sf_Capacity(), (unsigned long)uptimeSeconds,
             AppIpToString(ip, localIp), AppIpToString(gateway, localGateway), mac,
             Network_DhcpActive(), Network_DhcpEnabled(),
             status.linkUp, status.mode, APP_GETBIT(status.flags, FAN_BIT),
             APP_GETBIT(status.flags, TEST_BIT), status.current, status.currentValid, status.offset,
             status.rtcReadable, status.clockValid, status.hour, status.minute,
             APP_GETBIT(status.configFlags, fUPDATE), status.fanReason,
             (unsigned long)Control_VentilationSeconds());
    if (used < 0 || (size_t)used >= sizeof(httpWorkspace.text))
    {
        Http_Text(sock, "500 Internal Server Error", "Ошибка формирования статуса.");
        return;
    }
    snprintf_(httpWorkspace.text + used, sizeof(httpWorkspace.text) - (size_t)used,
             "\"inside\":[%d,%d,%d,%u,%lu,%u],\"outside\":[%d,%d,%d,%u,%lu,%u],"
             "\"runtime\":{\"unit\":%lu,\"motor\":%lu,\"heat\":%lu,\"source\":%u,"
             "\"backupValid\":%u,\"flashValid\":%u,\"flashFailed\":%u}}",
             status.tempIn, status.relIn, status.absIn, status.inErr, (unsigned long)status.numErrIn,
             status.inErr == 0 && status.tempIn != APP_TEMP_UNREAD,
             status.tempOut, status.relOut, status.absOut, status.outErr, (unsigned long)status.numErrOut,
             status.outErr == 0 && status.tempOut != APP_TEMP_UNREAD,
             (unsigned long)((uint64_t)config.hour_unit * APP_TIME_SCAN_SENSOR / 3600000U),
             (unsigned long)((uint64_t)config.hour_motor * APP_TIME_SCAN_SENSOR / 3600000U),
             (unsigned long)((uint64_t)config.hour_heat * APP_TIME_SCAN_SENSOR / 3600000U),
             (unsigned)runtime.source, runtime.backupValid, runtime.flashValid, Persistence_SaveFailed());
    Http_JsonHeader(sock);
    Http_Print(sock, httpWorkspace.text);
}

/**
 * @brief Отправляет историю показаний в формате JSON.
 * @param sock Номер аппаратного сокета W5500.
 */
static void Http_RenderHistory(uint8_t sock)
{
    uint32_t revision = AppHistory_Revision();
    char *text = httpWorkspace.text;
    const size_t capacity = sizeof(httpWorkspace.text);
    Http_JsonHeader(sock);
    size_t used = (size_t)snprintf_(text, capacity, "{\"stepSeconds\":%u,\"points\":[",
                                   APP_TIME_PRINT_CHART / 1000U);
    for (unsigned i = 0; i < APP_CHART_POINT; ++i) {
        if (capacity - used < 64U) {
            if (!Http_Send(sock, text, (uint16_t)used)) return;
            used = 0;
        }
        AppHistoryPoint point;
        if (!AppHistory_Read(revision, i, &point)) return;
        used += (size_t)snprintf_(text + used, capacity - used, "%s[%d,%d,%d,%d,%u,%u]",
                                 i ? "," : "", point.tempIn, point.tempOut, point.absIn, point.absOut,
                                 point.fanRan, point.validity);
    }
    memcpy(text + used, "]}", 3);
    Http_Print(sock, text);

}

static void Http_ApiHistory(uint8_t sock)
{
    if (!Http_PinHistory(sock)) {
        Http_Text(sock, "503 Service Unavailable", "History busy");
        return;
    }
    Http_Stream(sock, Http_RenderHistory);
}
/**
 * @brief Обрабатывает запрос изменения настроек.
 * @param sock Номер аппаратного сокета W5500.
 * @param request Данные HTTP-запроса.
 */
static __attribute__((noinline)) void Http_ApiSettings(uint8_t sock, const HttpRequest *request)
{
    if (request->post) {
        if (!request->settingsContent) {
            Http_Text(sock, "415 Unsupported Media Type", "Неверный формат настроек.");
        } else if (!request->hasLength || !request->length || request->length >= 512U ||
                   !Http_ReadBody(sock, httpWorkspace.text, (uint16_t)request->length) ||
                   memchr(httpWorkspace.text, '\0', request->length)) {
            Http_Text(sock, "400 Bad Request", "Некорректный запрос настроек.");
        } else {
            httpWorkspace.text[request->length] = '\0';
            Http_Print(sock, Http_ParseSettings(httpWorkspace.text, true));
        }
        return;
    }

    type_setting_eeprom config;
    bool pending = Persistence_SavePending();
    AppState_CopySettings(&config);
    char ip[16], dns[16], gateway[16], mask[16];
    size_t used = (size_t)snprintf_(httpWorkspace.text, sizeof(httpWorkspace.text),
             "{\"pending\":%u,\"mode\":%u,\"flags\":%u,\"IP\":\"%s\",\"DNS\":\"%s\","
             "\"gateway\":\"%s\",\"mask\":\"%s\",\"CONST\":%u,\"CurMin\":%u,"
             "\"eTIN\":%d,\"eTOUT\":%d,\"eHIN\":%d,\"eHOUT\":%d,\"AVG\":%u,"
             "\"ntpServer\":\"%s\",\"timezone\":%d,\"saveFailed\":%u,"
             "\"rebootPending\":%u,\"rebootFailed\":%u,\"thresholds\":[",
             pending, config.mode, config.flag, AppIpToString(ip, config.ip),
             AppIpToString(dns, config.dns), AppIpToString(gateway, config.gateway),
             AppIpToString(mask, config.mask), config.constACS758, config.CurMin,
             config.eTIN, config.eTOUT, config.eHIN, config.eHOUT, config.averageWindow,
             config.ntpServer, config.timezoneMinutes, Persistence_SaveFailed(),
             Control_RebootRequested(), Persistence_RebootFailed());
    for (unsigned mode = 0; mode < APP_NUM_SETTING; ++mode) {
        uint16_t temperature, difference;
        Control_ModeThresholds((TYPE_MODE)mode, &temperature, &difference);
        used += (size_t)snprintf_(httpWorkspace.text + used, sizeof(httpWorkspace.text) - used, "%s[%u,%u]",
                                 mode ? "," : "", temperature, difference);
    }
    memcpy(httpWorkspace.text + used, "]}", 3);
    Http_JsonHeader(sock);
    Http_Print(sock, httpWorkspace.text);
}

/**
 * @brief Обрабатывает запрос перезагрузки устройства.
 * @param sock Номер аппаратного сокета W5500.
 * @param request Данные HTTP-запроса.
 */
static __attribute__((noinline)) void Http_ApiReboot(uint8_t sock, const HttpRequest *request)
{
    if (!request->post || !request->settingsContent || !request->hasLength || request->length != 0)
    {
        Http_Text(sock, "400 Bad Request", "POST без тела ожидается.");
        return;
    }
    ControlCommand command = { .reset = true };
    if (!Control_QueueCommand(&command))
    {
        Http_Text(sock, "503 Service Unavailable", "Команда перезапуска не принята.");
        return;
    }
    Persistence_ClearRebootFailure();
    Http_Text(sock, "202 Accepted", "Перезапуск принят.");
}

static __attribute__((noinline)) void Http_ApiFanTest(uint8_t sock, const HttpRequest *request)
{
    if (request->post)
    {
        if (!request->settingsContent || !request->hasLength || request->length != 0)
        {
            Http_Text(sock, "400 Bad Request", "POST без тела ожидается.");
            return;
        }
        ControlCommand command = { .fields = CONTROL_TEST_FAN };
        if (!Control_QueueCommand(&command))
        {
            Http_Text(sock, "409 Conflict", "Тест вентилятора сейчас недоступен.");
            return;
        }
        Http_Text(sock, "202 Accepted", "Тест вентилятора принят.");
        return;
    }

    uint16_t current;
    FanServiceStatus status = Control_ReadFanServiceTest(&current);
    snprintf_(httpWorkspace.text, sizeof(httpWorkspace.text),
              "{\"status\":%u,\"current\":%u}", (unsigned)status, (unsigned)current);
    Http_JsonHeader(sock);
    Http_Print(sock, httpWorkspace.text);
}

static __attribute__((noinline)) void Http_ApiCurrentCalibration(uint8_t sock, const HttpRequest *request)
{
    if (request->post)
    {
        if (!request->settingsContent || !request->hasLength || request->length != 0)
        {
            Http_Text(sock, "400 Bad Request", "POST без тела ожидается.");
            return;
        }
        ControlCommand command = { .fields = CONTROL_CALIBRATE_CURRENT };
        if (!Control_QueueCommand(&command))
        {
            Http_Text(sock, "409 Conflict", "Калибровка сейчас недоступна.");
            return;
        }
        Http_Text(sock, "202 Accepted", "Калибровка принята.");
        return;
    }

    uint16_t offset;
    CurrentCalibrationStatus status = Control_ReadCurrentCalibration(&offset);
    snprintf_(httpWorkspace.text, sizeof(httpWorkspace.text),
              "{\"status\":%u,\"offset\":%u}", (unsigned)status, (unsigned)offset);
    Http_JsonHeader(sock);
    Http_Print(sock, httpWorkspace.text);
}

/**
 * @brief Направляет запрос к обработчику API.
 * @param sock Номер аппаратного сокета W5500.
 * @param request Данные HTTP-запроса.
 * @param uptimeSeconds Время работы устройства, с.
 */
void Http_ApiDispatch(uint8_t sock, const HttpRequest *request, uint32_t uptimeSeconds)
{
    const char *path = request->path;
    if (!request->post && !strcmp(path, "/api/diag")) Http_DiagRead(sock);
    else if (request->post && !strcmp(path, "/api/diag/clear")) Http_DiagClear(sock, request);
    else if (WebInstall_Active()) Http_Text(sock, "503 Service Unavailable", "Идёт установка.");
    else if (!request->post && !strcmp(path, "/api/diag/throughput")) Http_StartThroughput(sock);
    else if (!request->post && !strcmp(path, "/api/diag/acs")) {
        static AcsDiagnostic a;
        Control_ReadAcsDiagnostic(&a);
        Http_JsonHeader(sock);
        snprintf_(httpWorkspace.text, sizeof(httpWorkspace.text),
            "{\"seq\":%u,\"ageMs\":%u,\"rateHz\":8000,\"cutoffHz\":300,\"valid\":%u,"
            "\"zero10\":%u,\"rms\":%u,\"noise\":%u,\"ready\":%u,\"spikes\":%u,\"rejected\":%u,\"gaps\":%u,"
            "\"fan\":%u,\"auto\":%u,\"before10\":%u,\"cpuPermille\":%u}",
            (unsigned)a.seq, (unsigned)(HAL_GetTick()-a.tick), a.valid, a.zero10,
            a.rms, a.noise, a.ready, a.spikes, (unsigned)a.rejected, (unsigned)a.gaps,
            a.fan, a.automatic, a.before10, appCpuPermille);
        Http_Print(sock, httpWorkspace.text);
    }
    else if (!request->post && !strcmp(path, "/api/diag/file-transfer")) {
        Http_JsonHeader(sock);
        Http_FileTimingReport(sock);
    }
    else if (!request->post && !strcmp(path, "/api/status")) Http_ApiStatus(sock, uptimeSeconds);
    else if (!request->post && !strcmp(path, "/api/history")) Http_ApiHistory(sock);
    else if (!strcmp(path, "/api/settings")) Http_ApiSettings(sock, request);
    else if (!strcmp(path, "/api/reboot")) Http_ApiReboot(sock, request);
    else if (request->post && !strncmp(path, "/api/ventilation/", 17))
    {
        const char *duration = path + 17;
        ControlCommand command = { .fields = CONTROL_VENTILATION_TIMER };
        if (!strcmp(duration, "15")) command.ventilationMinutes = 15;
        else if (!strcmp(duration, "30")) command.ventilationMinutes = 30;
        else if (!strcmp(duration, "60")) command.ventilationMinutes = 60;
        else if (strcmp(duration, "cancel")) {
            Http_Text(sock, "400 Bad Request", "Недопустимый интервал.");
            return;
        }
        if (!request->settingsContent || !request->hasLength || request->length != 0) {
            Http_Text(sock, "400 Bad Request", "POST без тела ожидается.");
        } else if (!Control_QueueCommand(&command)) {
            Http_Text(sock, "409 Conflict", "Команда не принята.");
        } else {
            Http_Text(sock, "202 Accepted", "Команда принята.");
        }
    }
    else if (!strcmp(path, "/api/fan-test")) Http_ApiFanTest(sock, request);
    else if (!strcmp(path, "/api/current-calibration")) Http_ApiCurrentCalibration(sock, request);
    else Http_Text(sock, "404 Not Found", "Метод API не найден.");
}
