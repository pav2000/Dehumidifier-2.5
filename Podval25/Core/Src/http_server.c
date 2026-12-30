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

/** Принимает HTTP-запросы и передаёт ответы и веб-файлы. */

#include <string.h>
#include <stdlib.h>
#include <ctype.h>
#include "../Lib/EmbeddedLib/printf.h"
#include "http_internal.h"
#include "network_ethernet.h"
#include "web_install.h"
#include "../Lib/SerialFlash/serial_flash_c.h"
#include "../Lib/w5500/socket.h"
#include "app_diag.h"
#include "main.h"
#include "cmsis_os2.h"

static AppDiagObservation s_httpOpen, s_httpListen, s_httpTx, s_webRead; /**< Состояние регистрации открытия HTTP-сокета. Состояние регистрации прослушивания HTTP-сокета. Состояние регистрации передачи HTTP. Состояние регистрации чтения веб-файлов. */
static int32_t s_responseError; /**< Код ошибки при отправке ответа. */
static bool s_responseSent; /**< Признак отправки данных ответа. */

_Alignas(4) HttpWorkspace httpWorkspace; /**< Общий буфер HTTP-запросов и сетевых данных. */

/**
 * @brief Инициализирует состояние HTTP-сервера.
 */
void Http_Init(void)
{
    s_httpOpen = (AppDiagObservation){0};
    s_httpListen = (AppDiagObservation){0};
}

/**
 * @brief Передаёт данные клиенту через сокет.
 * @param sock Номер аппаратного сокета W5500.
 * @param data Данные для передачи.
 * @param length Размер данных, байт.
 * @return true при успешной передаче.
 */
bool Http_Send(uint8_t sock, const void *data, uint16_t length)
{
    if (s_responseError) return false;
    const uint8_t *bytes = data;
    uint32_t last = HAL_GetTick();
    while (length)
    {
        int32_t sent = send(sock, (uint8_t *)bytes, length);
        if (sent == SOCK_BUSY)
        {
            if (HAL_GetTick() - last >= 5000U)
            {
                s_responseError = SOCKERR_TIMEOUT;
                return false;
            }
            osDelay(1);
            continue;
        }
        if (sent < 0)
        {
            s_responseError = sent;
            return false;
        }
        s_responseSent = true;
        bytes += sent;
        length -= (uint16_t)sent;
        last = HAL_GetTick();
    }
    return true;
}

/**
 * @brief Передаёт строку клиенту.
 * @param sock Номер аппаратного сокета W5500.
 * @param s Строка для обработки или передачи.
 */
void Http_Print(uint8_t sock, const char *s)
{
    (void)Http_Send(sock, s, (uint16_t)strlen(s));
}

/**
 * @brief Передаёт строку с переводом строки.
 * @param sock Номер аппаратного сокета W5500.
 * @param s Строка для обработки или передачи.
 */
void Http_Println(uint8_t sock, const char *s)
{
    Http_Print(sock, s);
    Http_Print(sock, "\r\n");
}

/**
 * @brief Читает байт из сокета.
 * @param sock Номер аппаратного сокета W5500.
 * @param out Буфер результата.
 * @return true при получении байта.
 */
static bool Http_ReadByte(uint8_t sock, char *out)
{
    uint8_t b;
    if (getSn_RX_RSR(sock) == 0) { return false; }
    if (recv(sock, &b, 1) <= 0) { return false; }
    *out = (char)b;
    return true;
}

/**
 * @brief Предоставляет буфер загрузки файлов.
 * @return Указатель на рабочий буфер.
 */
char *Http_UploadScratch(void) { return httpWorkspace.text + WEB_INSTALL_MANIFEST_LIMIT; }

/**
 * @brief Проверяет соединение HTTP-клиента.
 * @param sock Номер аппаратного сокета W5500.
 * @return true при активном соединении.
 */
static bool Http_Connected(uint8_t sock)
{
    uint8_t state = getSn_SR(sock);
    return state == SOCK_ESTABLISHED || state == SOCK_CLOSE_WAIT;
}

/**
 * @brief Читает строку запроса с ограничением времени.
 * @param sock Номер аппаратного сокета W5500.
 * @param line Буфер строки запроса.
 * @param capacity Размер буфера, байт.
 * @param started Метка начала чтения, мс.
 * @return 1 при успехе, 0 при усечении, -1 при обрыве или ошибке.
 */
static int Http_ReadLine(uint8_t sock, char *line, size_t capacity, uint32_t started)
{
    size_t used = 0;
    bool overflow = false, cr = false;
    while (HAL_GetTick() - started < 5000U && Http_Connected(sock)) {
        char ch;
        if (!Http_ReadByte(sock, &ch)) {
            if (getSn_SR(sock) == SOCK_CLOSE_WAIT) return -1;
            osDelay(1);
            continue;
        }
        if (ch == '\n') {
            line[used] = '\0';
            return cr ? !overflow : -1;
        }
        if (cr || !ch) return -1;
        if (ch == '\r') cr = true;
        else if (used + 1U < capacity) line[used++] = ch;
        else overflow = true;
    }
    return -1;
}

/**
 * @brief Проверяет имя HTTP-заголовка.
 * @param header Строка HTTP-заголовка.
 * @param name Имя файла, поля или сервера.
 * @return true при совпадении.
 */
static bool Http_HeaderIs(const char *header, const char *name)
{
    while (*name && tolower((unsigned char)*header) == *name) { ++header; ++name; }
    return !*name && *header == ':';
}

/**
 * @brief Разбирает строку и заголовки запроса.
 * @param sock Номер аппаратного сокета W5500.
 * @param request Данные HTTP-запроса.
 * @return true при корректном запросе.
 */
static bool Http_ReadRequest(uint8_t sock, HttpRequest *request)
{
    uint32_t started = HAL_GetTick();
    bool active = WebInstall_Active();
    char *line = active ? Http_UploadScratch() : httpWorkspace.text;
    if (Http_ReadLine(sock, line, active ? HTTP_UPLOAD_CHUNK : sizeof(httpWorkspace.text), started) != 1)
        return false;

    if (!strncmp(line, "GET ", 4)) request->path = line + 4;
    else if (!strncmp(line, "POST ", 5)) {
        request->post = true;
        request->path = line + 5;
    } else return false;

    char *end = strchr(request->path, ' ');
    if (!end || (strcmp(end, " HTTP/1.1") && strcmp(end, " HTTP/1.0")) ||
        *request->path != '/') return false;
    *end = '\0';

    char header[96];
    for (;;) {
        int result = Http_ReadLine(sock, header, sizeof(header), started);
        if (result < 0) return false;
        if (!header[0]) return result == 1;
        if (header[0] == ' ' || header[0] == '\t') return false;
        bool length = Http_HeaderIs(header, "content-length");
        bool install = Http_HeaderIs(header, "x-web-install");
        bool content = Http_HeaderIs(header, "content-type");
        /* Эти режимы передачи сервером не поддерживаются. */
        if (Http_HeaderIs(header, "transfer-encoding") || Http_HeaderIs(header, "expect"))
            return false;
        if (!length && !install && !content) continue;

        if (!result) {
            if (content) continue;
            return false;
        }
        char *value = strchr(header, ':') + 1;
        while (*value == ' ' || *value == '\t') ++value;
        char *last = value + strlen(value);
        while (last > value && (last[-1] == ' ' || last[-1] == '\t')) *--last = '\0';
        if (length) {
            /* Повторная длина создаёт неоднозначную границу тела запроса. */
            if (request->hasLength || !WebInstall_ParseSize(value, &request->length)) return false;
            request->hasLength = true;
        } else if (content) {
            request->settingsContent = !strcmp(value, "application/vnd.podval.settings");
            request->diagClearContent = !strcmp(value, "application/vnd.podval.diag-clear");
        } else {
            if (request->hasInstallHeader) return false;
            request->hasInstallHeader = true;
            request->begin = !strcmp(value, "begin");
            if (!request->begin && !WebInstall_ParseSize(value, &request->session)) return false;
        }
    }
}

/**
 * @brief Отправляет текстовый HTTP-ответ.
 * @param sock Номер аппаратного сокета W5500.
 * @param status Строка статуса HTTP.
 * @param message Текст ответа.
 */
void Http_Text(uint8_t sock, const char *status, const char *message)
{
    Http_Print(sock, "HTTP/1.1 ");
    Http_Println(sock, status);
    Http_Print(sock, "Content-Type: text/plain; charset=utf-8\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n");
    Http_Print(sock, message);
}

/**
 * @brief Читает тело запроса с ограничением времени.
 * @param sock Номер аппаратного сокета W5500.
 * @param data Буфер для тела запроса.
 * @param count Число байтов для чтения.
 * @param started Монотонная метка времени, мс.
 * @return true при полном чтении.
 */
bool Http_ReadBody(uint8_t sock, void *data, uint16_t count, uint32_t started)
{
    uint8_t *bytes = data;
    uint32_t last = HAL_GetTick();
    while (count) {
        uint32_t now = HAL_GetTick();
        if (!Http_Connected(sock) || now - last >= 5000U || now - started >= 115000U)
            return false;

        uint16_t available = getSn_RX_RSR(sock);
        /* Ожидаем данные без блокирующего чтения, контролируя таймаут. */
        if (!available) {
            if (getSn_SR(sock) == SOCK_CLOSE_WAIT) return false;
            osDelay(1);
            continue;
        }
        int32_t got = recv(sock, bytes, available < count ? available : count);
        if (got <= 0) return false;
        bytes += got;
        count -= (uint16_t)got;
        last = HAL_GetTick();
    }
    return true;
}

/**
 * @brief Отправляет страницу установки веб-файлов.
 * @param sock Номер аппаратного сокета W5500.
 */
static void Http_InstallPage(uint8_t sock)
{
    Http_Print(sock, "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n"
                     "Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n");
    Http_Print(sock, WebInstall_PageHead);
    uint32_t capacity = Sf_Capacity();
    if (!capacity) Http_Print(sock, "<p>Внешняя Flash не обнаружена</p>");
    else if (WebInstall_Active()) Http_Print(sock, "<p>Идёт установка</p>");
    else if (WebInstall_Installed()) Http_Print(sock, "<p>Интерфейс установлен</p>");
    else Http_Print(sock, "<p>Интерфейс не установлен</p>");
    Http_Print(sock, "<div id='drop'><b>Перетащите файлы сюда</b><span>или</span>"
                     "<input id='input' type='file' multiple hidden>"
                     "<button id='pick' type='button'>Выбрать файлы…</button></div><ul id='files'></ul>"
                     "<p class='hint'>Установка заменит весь веб-интерфейс.<br>Настройки осушителя сохранятся.</p>"
                     "<button id='go' type='button' disabled>Установить</button>"
                     "<p id='status' role='status'></p><progress id='progress' hidden></progress>");
    Http_Print(sock, "<section aria-labelledby='log-title'><h2 id='log-title'>Журнал событий</h2>"
                     "<pre id='diag-log' tabindex='0' aria-labelledby='log-title'></pre>"
                     "<div class='log-actions'><button id='diag-refresh' type='button'>Обновить</button>"
                     "<button id='diag-clear' type='button'>Очистить</button>"
                     "<button id='diag-save' type='button'>Сохранить</button>"
                     "<span id='diag-status' role='status'></span></div></section>");
    char footer[100];
    if (capacity && (capacity % (1U << 20)) == 0) {
        snprintf_(footer, sizeof(footer), "<footer>Прошивка v%d · Flash %lu МиБ</footer>",
                 APP_VERSION, (unsigned long)(capacity >> 20));
    } else if (capacity) {
        snprintf_(footer, sizeof(footer), "<footer>Прошивка v%d · Flash %lu КиБ</footer>",
                 APP_VERSION, (unsigned long)(capacity >> 10));
    } else {
        snprintf_(footer, sizeof(footer), "<footer>Прошивка v%d · Flash недоступна</footer>", APP_VERSION);
    }
    Http_Print(sock, footer);
    Http_Print(sock, WebInstall_PageScript);
}

/**
 * @brief Обрабатывает начало установки веб-файлов.
 * @param sock Номер аппаратного сокета W5500.
 * @param request Данные HTTP-запроса.
 */
static void Http_InstallStart(uint8_t sock, const HttpRequest *request)
{
    static AppDiagObservation manifest = { .seen = true };
    if (!request->begin || !request->hasLength || !request->length ||
        request->length >= WEB_INSTALL_MANIFEST_LIMIT) {
        AppDiag_Observe(&manifest, APP_DIAG_EVENT_INSTALL_REQUEST, APP_DIAG_INSTALL_MANIFEST, 0);
        Http_Text(sock, "400 Bad Request", "Недопустимый список файлов.");
    } else if (!Sf_Capacity()) {
        Http_Text(sock, "503 Service Unavailable", "Внешняя Flash не обнаружена.");
    } else if (WebInstall_Active()) {
        Http_Text(sock, "409 Conflict", "Уже идёт установка. При обрыве повторите попытку через минуту.");
    } else if (!Http_ReadBody(sock, httpWorkspace.text, (uint16_t)request->length, HAL_GetTick())) {
        AppDiag_Observe(&manifest, APP_DIAG_EVENT_INSTALL_REQUEST, APP_DIAG_INSTALL_ABORT, 0);
        Http_Text(sock, "408 Request Timeout", "Список файлов получен не полностью.");
    } else {
        httpWorkspace.text[request->length] = '\0';
        uint32_t session;
        if (!WebInstall_ManifestValid(httpWorkspace.text, request->length)) {
            AppDiag_Observe(&manifest, APP_DIAG_EVENT_INSTALL_REQUEST, APP_DIAG_INSTALL_MANIFEST, 0);
            Http_Text(sock, "400 Bad Request", "Проверьте имена, размеры, наличие index.html и ёмкость Flash.");
        } else if (!WebInstall_Start(httpWorkspace.text, HAL_GetTick(), &session)) {
            Http_Text(sock, "500 Internal Server Error", "Ошибка подготовки Flash к установке.");
        } else {
            AppDiag_Observe(&manifest, APP_DIAG_EVENT_INSTALL_REQUEST, APP_DIAG_OK, 0);
            char id[11];
            snprintf_(id, sizeof(id), "%lu", (unsigned long)session);
            Http_Text(sock, "202 Accepted", id);
        }
    }
}

/**
 * @brief Принимает файл в рамках установки.
 * @param sock Номер аппаратного сокета W5500.
 * @param request Данные HTTP-запроса.
 * @param name Имя файла, поля или сервера.
 */
static void Http_InstallFile(uint8_t sock, const HttpRequest *request, const char *name)
{
    static AppDiagObservation fileRequest = { .seen = true };
    if (!request->hasLength || !WebInstall_MatchFile(name, request->length)) {
        AppDiag_Observe(&fileRequest, APP_DIAG_EVENT_INSTALL_REQUEST, APP_DIAG_INSTALL_FILE, 0);
        Http_Text(sock, "409 Conflict", "Файл или размер не совпадает со списком установки.");
        return;
    }
    AppDiag_Observe(&fileRequest, APP_DIAG_EVENT_INSTALL_REQUEST, APP_DIAG_OK, 0);
    if (!WebInstall_OpenFile()) {
        Http_Text(sock, "500 Internal Server Error", "Ошибка создания файла.");
        return;
    }

    char *buffer = Http_UploadScratch();
    uint32_t started = HAL_GetTick();
    uint32_t remaining = request->length;
    while (remaining) {
        uint16_t count = remaining > HTTP_UPLOAD_CHUNK ? HTTP_UPLOAD_CHUNK : (uint16_t)remaining;
        if (!Http_ReadBody(sock, buffer, count, started)) {
            WebInstall_Abort();
            Http_Text(sock, "408 Request Timeout", "Файл получен не полностью. Начните установку заново.");
            return;
        }
        if (!WebInstall_Write(buffer, count)) {
            Http_Text(sock, "500 Internal Server Error", "Ошибка записи во Flash.");
            return;
        }
        remaining -= count;
    }
    if (WebInstall_EndFile(HAL_GetTick())) Http_Text(sock, "200 OK", "OK");
    else {
        WebInstall_Abort();
        Http_Text(sock, "500 Internal Server Error", "Ошибка завершения записи файла.");
    }
}

/**
 * @brief Направляет запрос установки обработчику.
 * @param sock Номер аппаратного сокета W5500.
 * @param request Данные HTTP-запроса.
 */
static void Http_InstallRequest(uint8_t sock, const HttpRequest *request)
{
    const char *path = request->path;
    if (request->post && !strcmp(path, "/install/start")) {
        Http_InstallStart(sock, request);
    } else if (!WebInstall_Session(request->session)) {
        Http_Text(sock, "409 Conflict", "Установка не запущена или сеанс закончился.");
    } else if (!request->post && !strcmp(path, "/install/status")) {
        WebInstallState state = WebInstall_State();
        Http_Text(sock, "200 OK", state == WEB_INSTALL_READY ? "ready" :
                                state == WEB_INSTALL_ERASING ? "erasing" : "failed");
    } else if (request->post && !strncmp(path, "/install/file/", 14)) {
        Http_InstallFile(sock, request, path + 14);
    } else if (request->post && !strcmp(path, "/install/finish") &&
               request->hasLength && !request->length) {
        if (WebInstall_Commit()) Http_Text(sock, "200 OK", "OK");
        else Http_Text(sock, "409 Conflict", "Комплект файлов не установлен.");
    } else {
        Http_Text(sock, "404 Not Found", "Страница не найдена.");
    }
}

/**
 * @brief Определяет MIME-тип по имени файла.
 * @param name Имя файла, поля или сервера.
 * @return Строка MIME-типа.
 */
static const char *Http_FileType(const char *name)
{
    const char *extension = strrchr(name, '.');
    if (extension) {
        if (!strcmp(extension, ".html") || !strcmp(extension, ".htm")) return "text/html; charset=utf-8";
        if (!strcmp(extension, ".css")) return "text/css; charset=utf-8";
        if (!strcmp(extension, ".js") || !strcmp(extension, ".mjs")) return "text/javascript; charset=utf-8";
        if (!strcmp(extension, ".json")) return "application/json";
        if (!strcmp(extension, ".svg")) return "image/svg+xml";
        if (!strcmp(extension, ".txt")) return "text/plain; charset=utf-8";
        if (!strcmp(extension, ".png")) return "image/png";
        if (!strcmp(extension, ".jpg") || !strcmp(extension, ".jpeg")) return "image/jpeg";
        if (!strcmp(extension, ".ico")) return "image/x-icon";
    }
    return "application/octet-stream";
}

/**
 * @brief Перенаправляет клиента на установку веб-файлов.
 * @param sock Номер аппаратного сокета W5500.
 */
static void Http_RedirectInstall(uint8_t sock)
{
    Http_Print(sock, "HTTP/1.1 302 Found\r\nLocation: /install\r\nCache-Control: no-store\r\n"
                     "Content-Length: 0\r\nConnection: close\r\n\r\n");
}

/**
 * @brief Регистрирует результат чтения веб-файла.
 * @param status Код состояния операции.
 */
static void LogWebRead(SfStatus status)
{
    AppDiagCode code = status == SF_OK ? APP_DIAG_OK :
                       status == SF_CORRUPT ? APP_DIAG_SF_CORRUPT : APP_DIAG_SF_READ;
    AppDiag_Observe(&s_webRead, APP_DIAG_EVENT_WEB_READ, code, (uint32_t)status);
}

/**
 * @brief Передаёт клиенту файл из внешней Flash.
 * @param sock Номер аппаратного сокета W5500.
 * @param name Имя файла, поля или сервера.
 * @param index Индекс запрашиваемого элемента.
 */
static void Http_ServeFile(uint8_t sock, const char *name, bool index)
{
    SfFile file;
    SfStatus status = WebInstall_FileName(name) ? Sf_Open(name, &file) : SF_NOT_FOUND;
    if (status != SF_OK) {
        if (status == SF_IO || status == SF_CORRUPT) LogWebRead(status);
        if (index) Http_RedirectInstall(sock);
        else Http_Text(sock, "404 Not Found", "Файл не найден.");
        return;
    }

    char *buffer = Http_UploadScratch();
    uint16_t count = file.size > HTTP_UPLOAD_CHUNK ? HTTP_UPLOAD_CHUNK : (uint16_t)file.size;
    if (count && (status = Sf_Read(&file, 0, buffer, count)) != SF_OK) {
        LogWebRead(status);
        if (index) Http_RedirectInstall(sock);
        else Http_Text(sock, "503 Service Unavailable", "Ошибка чтения Flash.");
        return;
    }

    const char *type = Http_FileType(name);
    char header[192];
    snprintf_(header, sizeof(header), "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %lu\r\n"
             "Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n",
             type, (unsigned long)file.size);
    if (!Http_Send(sock, header, (uint16_t)strlen(header))) return;
    uint32_t offset = 0;
    while (count) {
        if (!Http_Send(sock, buffer, count)) return;
        offset += count;
        uint32_t remaining = file.size - offset;
        count = remaining > HTTP_UPLOAD_CHUNK ? HTTP_UPLOAD_CHUNK : (uint16_t)remaining;
        if (count && (status = Sf_Read(&file, offset, buffer, count)) != SF_OK)
        {
            LogWebRead(status);
            return;
        }
    }
    LogWebRead(SF_OK);
}

/**
 * @brief Выбирает обработчик HTTP-запроса и отправляет ответ.
 * @param sock Номер аппаратного сокета W5500.
 * @param uptimeSeconds Время работы устройства, с.
 */
static void Http_HandleRequest(uint8_t sock, uint32_t uptimeSeconds)
{
    HttpRequest request = {0};
    if (!Http_ReadRequest(sock, &request)) {
        Http_Text(sock, "400 Bad Request", "Некорректный HTTP-запрос.");
        return;
    }

    char *path = request.path;
    if (!request.post && !strncmp(path, "/get?", 5)) {
        if (WebInstall_Active()) Http_Text(sock, "503 Service Unavailable", "Идёт установка.");
        else Http_Print(sock, Http_ParseSettings(path + 5, false));
        return;
    }

    char *query = strchr(path, '?');
    if (query) *query = '\0';
    if (!request.post && !strcmp(path, "/install")) Http_InstallPage(sock);
    else if (!strncmp(path, "/install/", 9)) Http_InstallRequest(sock, &request);
    else if (!strncmp(path, "/api/", 5)) {
        Http_ApiDispatch(sock, &request, uptimeSeconds);
    }
    else if (!request.post && !strcmp(path, "/legacy") && !WebInstall_Active())
        Http_LegacyPage(sock);
    else if (!request.post && !strcmp(path, "/")) {
        if (WebInstall_Installed()) Http_ServeFile(sock, "index.html", true);
        else Http_RedirectInstall(sock);
    } else if (!request.post && WebInstall_Installed()) Http_ServeFile(sock, path + 1, false);
    else Http_Text(sock, "404 Not Found", "Страница не найдена.");
}

/**
 * @brief Обслуживает HTTP-сокет и входящие запросы.
 * @param uptimeSeconds Время работы устройства, с.
 */
void Http_Poll(uint32_t uptimeSeconds)
{
    uint8_t sr = getSn_SR(HTTP_SOCK);

    if (sr == SOCK_CLOSED)
    {
        /* Неблокирующий сокет позволяет Http_Send завершить выдачу при тайм-ауте. */
        int8_t result = socket(HTTP_SOCK, Sn_MR_TCP, HTTP_PORT, SF_IO_NONBLOCK);
        AppDiag_Observe(&s_httpOpen, APP_DIAG_EVENT_HTTP_OPEN,
                        result == HTTP_SOCK ? APP_DIAG_OK : APP_DIAG_NET_SOCKET, (uint32_t)result);
        return;
    }
    if (sr == SOCK_INIT)
    {
        int8_t result = listen(HTTP_SOCK);
        AppDiag_Observe(&s_httpListen, APP_DIAG_EVENT_HTTP_LISTEN,
                        result == SOCK_OK ? APP_DIAG_OK : APP_DIAG_NET_SOCKET, (uint32_t)result);
        return;
    }
    if (sr != SOCK_ESTABLISHED && sr != SOCK_CLOSE_WAIT) return;

    s_responseError = 0;
    s_responseSent = false;
    Http_HandleRequest(HTTP_SOCK, uptimeSeconds);
    if (s_responseSent || s_responseError)
        AppDiag_Observe(&s_httpTx, APP_DIAG_EVENT_HTTP_TX,
                        s_responseError ? APP_DIAG_NET_TX : APP_DIAG_OK, (uint32_t)s_responseError);
    int8_t disconnectResult = disconnect(HTTP_SOCK);
    /* Даём W5500 завершить TCP после отправки последних данных. */
    uint32_t closing = HAL_GetTick();
    while (disconnectResult >= SOCK_BUSY && getSn_SR(HTTP_SOCK) != SOCK_CLOSED &&
           HAL_GetTick() - closing < 5000U)
    {
        osDelay(1);
    }
    close(HTTP_SOCK);
}
