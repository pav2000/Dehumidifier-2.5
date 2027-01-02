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

/**
 * @brief Обслуживает HTTP на двух сокетах W5500 в одной задаче WebTask.
 *
 * Http_Poll() сначала проверяет запросы на сокетах 0 и 1, затем продвигает
 * файловые передачи. У каждого сокета свои указатели RX и состояние SEND.
 * Рабочий буфер STM32 общий. Ожидание сети не удерживает его, поэтому один
 * сокет может отвечать на /api/status, пока другой отдаёт PDF.
 *
 * Границу заголовков ищем в RX чтениями по 256 байт, до 512 байт за опрос.
 * Если запрос пришёл частями, сохраняем позицию и продолжаем при следующем
 * опросе. После CRLFCRLF разбираем заголовки блоками до точной границы,
 * оставляя тело POST в RX для соответствующего обработчика.
 *
 * Файл читается из внешней Flash порциями. Flash и W5500 используют одну
 * шину SPI, поэтому данные проходят через RAM STM32. Несколько чтений Flash
 * могут заполнить одну порцию TX перед SEND. Во время ожидания подтверждения
 * Http_PumpFile() возвращает управление опросу обоих сокетов.
 *
 * Сокет 0 отправляет до 8192 байт за SEND. На сокете 1 с TX 4096 байт
 * используем два MSS, если порция помещается в TX. При MSS 1460 это 2920 Б.
 * Перед следующей записью проверяем SENDOK, TX_RD и полное освобождение TX.
 * Для двух MSS подтверждение одного сегмента освобождает лишь 2636 Б.
 * Ослабление порога до размера следующей порции не дало ранних отправок.
 *
 * Замеры по LAN, PDF 305 763 Б:
 * - Сокет 1, переход с 4096 Б на два MSS: 86 -> 258 кБ/с по медиане,
 *   суммарное ожидание освобождения TX сократилось с 3,07 до 0,63 с.
 * - Между порциями PDF запрос статуса успевает завершиться. Блочное чтение
 *   заголовков сократило его медиану с 68,5 до 24,5 мс при PDF на сокете 0
 *   и с 59 до 17,5 мс при PDF на сокете 1.
 * - DMA 512 -> 1024 Б: запись PDF по SPI 160 -> 151 мс, скачивание
 *   371 -> 377 кБ/с. Оставили 512 Б, чтобы сохранить 1024 Б RAM.
 *
 * Замеры последней передачи выдаёт /api/diag/file-transfer.
 * Протоколы замеров и проверка SHA-256 приведены в W5500-performance-plan.md.
 */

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
#include "dwt_delay.h"
#include "cmsis_os2.h"

static AppDiagObservation s_httpOpen, s_httpListen, s_httpTx, s_webRead; /**< Состояние регистрации открытия HTTP-сокета. Состояние регистрации прослушивания HTTP-сокета. Состояние регистрации передачи HTTP. Состояние регистрации чтения веб-файлов. */
static int32_t s_responseError; /**< Код ошибки при отправке ответа. */


/** Кеш контрольных сумм веб-файлов до следующей установки. */
typedef struct {
    uint32_t address; /**< Адрес файла во внешней Flash. */
    uint32_t size; /**< Размер файла, байт. */
    uint32_t hash; /**< Тег содержимого. */
    bool valid; /**< Признак заполненной записи. */
} HttpFileTag;

static HttpFileTag s_fileTags[4]; /**< Кеш тегов, индекс вычисляется из адреса файла. */
static uint32_t s_idleSince[2]; /**< Момент обнаружения HTTP-соединения без данных, мс. */
static bool s_idle[2]; /**< Признаки ожидания первого байта на сокетах 0 и 1. */
static bool s_closing[2]; /**< Признаки завершения TCP на сокетах 0 и 1. */
typedef struct {
    void (*render)(uint8_t);
    bool history;
    bool waiting;
    bool acknowledged;
    bool more;
    uint16_t cursor;
    uint16_t queued;
    uint16_t limit;
    uint16_t capacity;
    uint16_t lastRead;
    uint32_t offset;
    uint32_t skip;
    uint32_t started;
} HttpDynamicResponse;

static HttpDynamicResponse s_dynamic[2];
static unsigned s_historyReaders;

/** Размер блока RX и бюджет поиска границы заголовков за один опрос. */
enum {
    HTTP_HEADER_BLOCK = 256, /**< Размер чтения из RX, байт. */
    HTTP_HEADER_POLL_BUDGET = 512 /**< Максимум просматриваемых байтов за опрос. */
};

/** Результаты поиска границы заголовков. Положительное значение равно их длине. */
enum {
    HTTP_HEADER_PENDING = 0, /**< Запрос ещё получен не полностью. */
    HTTP_HEADER_INVALID = -1, /**< Ошибка формата, тайм-аут или обрыв. */
    HTTP_HEADER_TOO_LARGE = -2 /**< Заголовки заполнили RX сокета. */
};

/** Состояние поиска пустой строки в непрочитанном кольце RX. */
typedef struct {
    uint32_t startedMs; /**< Момент получения первых байтов, мс. */
    uint16_t scanned; /**< Число проверенных байтов от Sn_RX_RD. */
    uint8_t delimiter; /**< Число совпавших байтов последовательности CRLFCRLF. */
} HttpHeaderScan;

/** Читатель заголовков с уже известной границей тела. */
typedef struct {
    uint16_t remaining; /**< Байты заголовков, ещё не полученные через recv. */
    uint16_t position; /**< Позиция следующего байта в блоке. */
    uint16_t end; /**< Число полученных байтов в блоке. */
    uint8_t socket; /**< Номер аппаратного сокета W5500. */
} HttpHeaderReader;

static HttpHeaderScan s_headerScan[2]; /**< Поиск границы заголовков на сокетах 0 и 1. */
typedef enum { HTTP_BODY_NONE, HTTP_BODY_SETTINGS, HTTP_BODY_MANIFEST, HTTP_BODY_FILE } HttpBodyKind;
typedef struct {
    HttpBodyKind kind;
    uint32_t remaining;
    uint32_t started;
    uint32_t progress;
    uint16_t available;
} HttpBodyState;

static HttpBodyState s_body[2];
static uint8_t s_headerBlock[HTTP_HEADER_BLOCK]; /**< Общий блок для просмотра и чтения RX. */

/** Замеры последней попытки потоковой отдачи файла. */
typedef struct {
    uint32_t sequence; /**< Номер передачи с момента запуска. */
    uint32_t bytes; /**< Размер файла, байт. */
    uint32_t startedMs; /**< Момент начала обработки файла, мс. */
    uint32_t totalMs; /**< Длительность обработки файла, мс. */
    uint32_t flashUs; /**< Длительность вызовов чтения Flash, мкс. */
    uint32_t spiUs; /**< Длительность записи заголовка и файла в TX W5500, мкс. */
    uint32_t sendOkUs; /**< Суммарное ожидание SENDOK, мкс. */
    uint32_t txFreeUs; /**< Суммарное ожидание освобождения TX после SENDOK, мкс. */
    uint32_t sends; /**< Число команд SEND, включая повторы. */
    uint32_t retries; /**< Число команд SEND для оставшихся данных. */
    uint32_t maxSendOkUs; /**< Самое долгое ожидание одного SENDOK, мкс. */
    uint16_t mss; /**< MSS второго HTTP-сокета, байт. */
    uint16_t batchLimit; /**< Максимальный размер порции SEND, байт. */
    uint8_t socket; /**< Сокет W5500, обслуживший запрос. */
    bool complete; /**< Признак успешной передачи всех порций. */
} HttpFileTiming;

/** Состояние отдачи файла между вызовами HTTP-опроса. */
typedef struct {
    SfFile file; /**< Дескриптор файла во внешней Flash. */
    HttpFileTag *tag; /**< Запись кеша для вычисляемого ETag или NULL. */
    HttpFileTiming timing; /**< Замер активной передачи. */
    uint32_t hash; /**< Накопленная контрольная сумма ETag. */
    uint32_t offset; /**< Число байтов файла, записанных в TX. */
    uint32_t batchStartedMs; /**< Момент отправки порции, мс. */
    uint32_t phaseStarted; /**< Отметка DWT для SENDOK или освобождения TX. */
    uint16_t cursor; /**< Позиция следующей записи в кольцо TX. */
    uint16_t capacity; /**< Размер TX-памяти сокета, байт. */
    uint16_t queued; /**< Байты заголовка и файла в текущей порции. */
    bool active; /**< Признак открытой передачи. */
    bool waiting; /**< Признак ожидания завершения SEND. */
    bool acknowledged; /**< Признак получения SENDOK для текущей команды. */
    bool generated; /**< Источник данных — рабочий буфер вместо Flash. */
} HttpFileTransfer;

static HttpFileTransfer s_fileTransfers[2]; /**< Передачи файлов, индекс равен номеру HTTP-сокета. */
static HttpFileTiming s_fileTiming; /**< Последний завершённый замер, доступный через API. */

_Alignas(4) HttpWorkspace httpWorkspace; /**< Общий буфер HTTP-запросов и сетевых данных. */

/**
 * @brief Инициализирует состояние HTTP-сервера.
 */
void Http_Init(void)
{
    memset(s_body, 0, sizeof(s_body));
    if (s_historyReaders) AppHistory_EndRead();
    s_historyReaders = 0;
    memset(s_dynamic, 0, sizeof(s_dynamic));
    s_httpOpen = (AppDiagObservation){0};
    s_httpListen = (AppDiagObservation){0};
    memset(s_fileTransfers, 0, sizeof(s_fileTransfers));
    memset(&s_fileTiming, 0, sizeof(s_fileTiming));
    memset(s_headerScan, 0, sizeof(s_headerScan));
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
    HttpDynamicResponse *tx = &s_dynamic[sock];
    if (s_responseError || tx->more) return false;
    if (length <= tx->skip) {
        tx->skip -= length;
        return true;
    }

    const uint8_t *bytes = (const uint8_t *)data + tx->skip;
    length -= (uint16_t)tx->skip;
    tx->skip = 0;
    uint16_t room = tx->limit - tx->queued;
    uint16_t count = length < room ? length : room;
    if (count) {
        uint32_t address = ((uint32_t)tx->cursor << 8) | (WIZCHIP_TXBUF_BLOCK(sock) << 3);
        WIZCHIP_WRITE_BUF(address, (uint8_t *)bytes, count);
        tx->cursor += count;
        tx->queued += count;
    }
    tx->more = count != length;
    return !tx->more;
}

void Http_Stream(uint8_t sock, void (*render)(uint8_t))
{
    HttpDynamicResponse *tx = &s_dynamic[sock];
    tx->render = render;
    /* Ограничиваем порцию согласованным MSS для клиентов с малым окном TCP. */
    uint16_t mss = getSn_MSSR(sock);
    if (mss && mss < tx->limit) tx->limit = mss;
    render(sock);
}

void Http_AbortStream(void)
{
    s_responseError = SOCKERR_BUFFER;
}

bool Http_PinHistory(uint8_t sock)
{
    if (!s_historyReaders && !AppHistory_BeginRead()) return false;
    ++s_historyReaders;
    s_dynamic[sock].history = true;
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
 * @brief Просматривает RX блоками до границы заголовков без изменения Sn_RX_RD.
 * @param sock Номер аппаратного сокета W5500.
 * @param available Число непрочитанных байтов в RX.
 * @param finished Признак завершения передачи клиентом.
 * @return Размер заголовков в байтах или результат HTTP_HEADER_*.
 */
static int16_t Http_ScanHeaders(uint8_t sock, uint16_t available, bool finished)
{
    static const char delimiter[] = "\r\n\r\n"; /**< Конец заголовков HTTP. */
    HttpHeaderScan *scan = &s_headerScan[sock];
    uint32_t now = HAL_GetTick();
    if (!scan->scanned) scan->startedMs = now;
    if (available < scan->scanned || now - scan->startedMs >= 5000U)
        return HTTP_HEADER_INVALID;

    uint16_t tail = available - scan->scanned;
    if (tail > HTTP_HEADER_POLL_BUDGET) tail = HTTP_HEADER_POLL_BUDGET;
    if (tail) {
        uint16_t base = getSn_RX_RD(sock);
        uint32_t block = (uint32_t)WIZCHIP_RXBUF_BLOCK(sock) << 3;
        do {
            uint16_t count = tail > sizeof(s_headerBlock) ? sizeof(s_headerBlock) : tail;
            uint16_t position = base + scan->scanned;
            WIZCHIP_READ_BUF(((uint32_t)position << 8) | block, s_headerBlock, count);
            for (uint16_t i = 0; i < count; ++i) {
                uint8_t ch = s_headerBlock[i];
                ++scan->scanned;
                if (ch == (uint8_t)delimiter[scan->delimiter]) {
                    if (++scan->delimiter == sizeof(delimiter) - 1U) return (int16_t)scan->scanned;
                } else {
                    if (!ch || ch == '\n' || (scan->delimiter & 1U)) return HTTP_HEADER_INVALID;
                    scan->delimiter = 0;
                }
            }
            tail -= count;
        } while (tail);
    }
    if (scan->scanned < available) return HTTP_HEADER_PENDING;
    if (finished) return HTTP_HEADER_INVALID;
    if (available >= getSn_RxMAX(sock)) return HTTP_HEADER_TOO_LARGE;
    return HTTP_HEADER_PENDING;
}

/**
 * @brief Возвращает очередной байт заголовков, пополняя буфер блоками.
 * @param reader Состояние чтения заголовков.
 * @return Байт от 0 до 255 или -1 при конце заголовков или ошибке.
 */
static int Http_HeaderByte(HttpHeaderReader *reader)
{
    if (reader->position == reader->end) {
        if (!reader->remaining) return -1;
        uint16_t count = reader->remaining > sizeof(s_headerBlock) ?
                         sizeof(s_headerBlock) : reader->remaining;
        int32_t received = recv(reader->socket, s_headerBlock, count);
        if (received <= 0) return -1;
        reader->remaining -= (uint16_t)received;
        reader->position = 0;
        reader->end = (uint16_t)received;
    }
    return s_headerBlock[reader->position++];
}

/**
 * @brief Читает строку из уже полученных заголовков.
 * @param reader Состояние чтения заголовков.
 * @param line Буфер строки запроса.
 * @param capacity Размер буфера, байт.
 * @return 1 при успехе, 0 при усечении, -1 при ошибке формата.
 */
static int Http_ReadLine(HttpHeaderReader *reader, char *line, size_t capacity)
{
    size_t used = 0;
    bool overflow = false, cr = false;
    for (;;) {
        int ch = Http_HeaderByte(reader);
        if (ch <= 0) return -1;
        if (ch == '\n') {
            line[used] = '\0';
            return cr ? !overflow : -1;
        }
        if (cr) return -1;
        if (ch == '\r') cr = true;
        else if (used + 1U < capacity) line[used++] = (char)ch;
        else overflow = true;
    }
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
 * @brief Разбирает заголовки и оставляет тело запроса в RX.
 * @param sock Номер аппаратного сокета W5500.
 * @param headerLength Длина заголовков до тела запроса, байт.
 * @param request Данные HTTP-запроса.
 * @return true при корректном запросе.
 */
static bool Http_ReadRequest(uint8_t sock, uint16_t headerLength, HttpRequest *request)
{
    HttpHeaderReader reader = { .remaining = headerLength, .socket = sock };
    bool active = WebInstall_Active();
    char *line = active ? Http_UploadScratch() : httpWorkspace.text;
    if (Http_ReadLine(&reader, line, active ? HTTP_UPLOAD_CHUNK : sizeof(httpWorkspace.text)) != 1)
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
        int result = Http_ReadLine(&reader, header, sizeof(header));
        if (result < 0) return false;
        if (!header[0]) return result == 1;
        if (header[0] == ' ' || header[0] == '\t') return false;
        bool length = Http_HeaderIs(header, "content-length");
        bool install = Http_HeaderIs(header, "x-web-install");
        bool content = Http_HeaderIs(header, "content-type");
        /* Эти режимы передачи сервером не поддерживаются. */
        if (Http_HeaderIs(header, "transfer-encoding") || Http_HeaderIs(header, "expect"))
            return false;
        if (!length && !install && !content) {
            if (result && Http_HeaderIs(header, "if-none-match")) {
                const char *tag = strchr(header, ':') + 1;
                while (*tag == ' ' || *tag == '\t') ++tag;
                size_t size = strlen(tag);
                while (size && (tag[size - 1] == ' ' || tag[size - 1] == '\t')) --size;
                if (size < sizeof(request->ifNoneMatch)) {
                    memcpy(request->ifNoneMatch, tag, size);
                    request->ifNoneMatch[size] = '\0';
                }
            }
            continue;
        }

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
 * @brief Читает полностью полученное тело запроса.
 * @param sock Номер аппаратного сокета W5500.
 * @param data Буфер для тела запроса.
 * @param count Число байтов для чтения.
 * @param started Монотонная метка времени, мс.
 * @return true при полном чтении.
 */
bool Http_ReadBody(uint8_t sock, void *data, uint16_t count)
{
    return !count || (Http_Connected(sock) && getSn_RX_RSR(sock) >= count &&
                      recv(sock, data, count) == count);
}
/**
 * @brief Отправляет страницу установки веб-файлов.
 * @param sock Номер аппаратного сокета W5500.
 */
typedef struct {
    uint32_t capacity;
    const char *status;
} HttpInstallSnapshot;

static HttpInstallSnapshot s_install[2];

static void Http_RenderInstall(uint8_t sock)
{
    Http_Print(sock, "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n"
                     "Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n");
    Http_Print(sock, WebInstall_PageHead);
    uint32_t capacity = s_install[sock].capacity;
    Http_Print(sock, s_install[sock].status);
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

static void Http_InstallPage(uint8_t sock)
{
    HttpInstallSnapshot *snapshot = &s_install[sock];
    snapshot->capacity = Sf_Capacity();
    if (!snapshot->capacity) snapshot->status = "<p>Внешняя Flash не обнаружена</p>";
    else if (WebInstall_Active()) snapshot->status = "<p>Идёт установка</p>";
    else if (WebInstall_Installed()) snapshot->status = "<p>Интерфейс установлен</p>";
    else snapshot->status = "<p>Интерфейс не установлен</p>";
    Http_Stream(sock, Http_RenderInstall);
}
/**
 * @brief Проверяет наличие файлов, открытых для отдачи клиентам.
 * @return true, если занят хотя бы один HTTP-сокет.
 */
static bool Http_HasFileTransfers(void)
{
    return s_fileTransfers[HTTP_SOCK].active || s_fileTransfers[HTTP_SOCK_SECONDARY].active;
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
    } else if (Http_HasFileTransfers() || s_dynamic[HTTP_SOCK].render ||
               s_dynamic[HTTP_SOCK_SECONDARY].render) {
        /* Перед установкой освобождаем файлы и рабочий буфер для манифеста. */
        Http_Text(sock, "503 Service Unavailable", "Дождитесь завершения активных ответов.");
    } else if (WebInstall_Active()) {
        Http_Text(sock, "409 Conflict", "Уже идёт установка. При обрыве повторите попытку через минуту.");
    } else if (!Http_ReadBody(sock, httpWorkspace.text, (uint16_t)request->length)) {
        AppDiag_Observe(&manifest, APP_DIAG_EVENT_INSTALL_REQUEST, APP_DIAG_INSTALL_ABORT, 0);
        Http_Text(sock, "408 Request Timeout", "Список файлов получен не полностью.");
    } else {
        httpWorkspace.text[request->length] = '\0';
        uint32_t session;
        if (!WebInstall_ManifestValid(httpWorkspace.text, request->length)) {
            AppDiag_Observe(&manifest, APP_DIAG_EVENT_INSTALL_REQUEST, APP_DIAG_INSTALL_MANIFEST, 0);
            Http_Text(sock, "400 Bad Request", "Проверьте имена, размеры, наличие index.html и ёмкость Flash.");
        } else {
            /* Начало установки может стереть Flash даже при последующей ошибке. */
            memset(s_fileTags, 0, sizeof(s_fileTags));
            if (!WebInstall_Start(httpWorkspace.text, HAL_GetTick(), &session)) {
                Http_Text(sock, "500 Internal Server Error", "Ошибка подготовки Flash к установке.");
                return;
            }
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

    uint32_t now = HAL_GetTick();
    s_body[sock] = (HttpBodyState){ HTTP_BODY_FILE, request->length, now, now, 0 };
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
 * @brief Регистрирует результат ответа и запускает завершение TCP.
 * @param sock Номер сокета W5500.
 * @param sent Признак отправки данных ответа.
 * @param error Ошибка сокета или 0.
 */
static void Http_EndResponse(uint8_t sock, bool sent, int32_t error)
{
    if (sent || error)
        AppDiag_Observe(&s_httpTx, APP_DIAG_EVENT_HTTP_TX,
                        error ? APP_DIAG_NET_TX : APP_DIAG_OK, (uint32_t)error);
    if (disconnect(sock) < SOCK_BUSY) {
        close(sock);
    } else {
        s_closing[sock] = true;
        s_idleSince[sock] = HAL_GetTick();
    }
}

static void Http_EndDynamic(uint8_t sock, bool sent, int32_t error)
{
    HttpDynamicResponse *tx = &s_dynamic[sock];
    if (tx->history && --s_historyReaders == 0) AppHistory_EndRead();
    *tx = (HttpDynamicResponse){0};
    Http_EndResponse(sock, sent, error);
}

static void Http_StartDynamicBatch(uint8_t sock)
{
    HttpDynamicResponse *tx = &s_dynamic[sock];
    tx->waiting = true;
    tx->acknowledged = false;
    tx->lastRead = getSn_TX_RD(sock);
    tx->started = HAL_GetTick();
    setSn_TX_WR(sock, tx->cursor);
    setSn_CR(sock, Sn_CR_SEND);
}

static void Http_FinishResponse(uint8_t sock)
{
    HttpDynamicResponse *tx = &s_dynamic[sock];
    if (s_responseError || !tx->queued || (tx->more && !tx->render)) {
        int32_t error = s_responseError;
        if (!error && tx->more) error = SOCKERR_BUFFER;
        Http_EndDynamic(sock, false, error);
        return;
    }
    Http_StartDynamicBatch(sock);
}

static void Http_PollResponse(uint8_t sock)
{
    HttpDynamicResponse *tx = &s_dynamic[sock];
    uint8_t flags = getSn_IR(sock);
    uint32_t now = HAL_GetTick();
    uint16_t read = getSn_TX_RD(sock);
    if (read != tx->lastRead) {
        tx->lastRead = read;
        tx->started = now;
    }
    if ((flags & Sn_IR_TIMEOUT) || now - tx->started >= 10000U) {
        Http_EndDynamic(sock, false, SOCKERR_TIMEOUT);
        return;
    }
    if (!Http_Connected(sock)) {
        Http_EndDynamic(sock, false, SOCKERR_SOCKSTATUS);
        return;
    }
    if (!tx->acknowledged) {
        if (!(flags & Sn_IR_SENDOK)) return;
        setSn_IR(sock, Sn_IR_SENDOK);
        if (read != tx->cursor) {
            setSn_CR(sock, Sn_CR_SEND);
            return;
        }
        tx->acknowledged = true;
    }
    if (getSn_TX_FSR(sock) != tx->capacity) return;
    if (!tx->more) {
        Http_EndDynamic(sock, true, 0);
        return;
    }

    tx->offset += tx->queued;
    /* Рендерер использует тот же снимок и пишет только следующую порцию. */
    tx->skip = tx->offset;
    tx->queued = 0;
    tx->more = false;
    s_responseError = 0;
    tx->render(sock);
    Http_FinishResponse(sock);
}

static void Http_PrepareResponse(uint8_t sock)
{
    HttpDynamicResponse *tx = &s_dynamic[sock];
    tx->cursor = getSn_TX_WR(sock);
    tx->limit = getSn_TX_FSR(sock);
    tx->capacity = getSn_TxMAX(sock);
    s_responseError = 0;
}
/**
 * @brief Записывает данные в текущую порцию TX и учитывает длительность SPI.
 * @param transfer Состояние передачи файла.
 * @param data Буфер данных.
 * @param count Размер порции, байт.
 */
static void Http_AppendFileBatch(HttpFileTransfer *transfer, uint8_t *data, uint16_t count)
{
    uint32_t address = ((uint32_t)transfer->cursor << 8) |
                       ((uint32_t)WIZCHIP_TXBUF_BLOCK(transfer->timing.socket) << 3);
    uint32_t started = DWT_Cycles();
    WIZCHIP_WRITE_BUF(address, data, count);
    transfer->timing.spiUs += DWT_ElapsedUs(started);
    transfer->cursor += count;
    transfer->queued += count;
}

/**
 * @brief Дописывает в TX содержимое файла и обновляет тег.
 * @param transfer Состояние передачи файла.
 * @param data Байты файла из Flash.
 * @param count Число байтов файла.
 */
static void Http_AppendFileData(HttpFileTransfer *transfer, char *data, uint16_t count)
{
    if (transfer->tag) {
        for (uint16_t i = 0; i < count; ++i)
            transfer->hash = (transfer->hash ^ (uint8_t)data[i]) * 16777619U;
    }
    Http_AppendFileBatch(transfer, (uint8_t *)data, count);
    transfer->offset += count;
}

/**
 * @brief Запускает SEND на загруженной порции.
 * @param transfer Состояние передачи файла.
 */
static void Http_SendFileBatch(HttpFileTransfer *transfer)
{
    transfer->phaseStarted = DWT_Cycles();
    setSn_CR(transfer->timing.socket, Sn_CR_SEND);
    ++transfer->timing.sends;
    transfer->acknowledged = false;
}

/**
 * @brief Учитывает интервал ожидания SENDOK.
 * @param transfer Состояние передачи файла.
 */
static void Http_RecordSendWait(HttpFileTransfer *transfer)
{
    uint32_t elapsed = DWT_ElapsedUs(transfer->phaseStarted);
    transfer->timing.sendOkUs += elapsed;
    if (elapsed > transfer->timing.maxSendOkUs) transfer->timing.maxSendOkUs = elapsed;
}

/**
 * @brief Завершает передачу, сохраняет замер и закрывает ответ.
 * @param transfer Состояние передачи файла.
 * @param error Ошибка сокета или 0.
 */
static void Http_EndFile(HttpFileTransfer *transfer, int32_t error)
{
    transfer->active = false;
    if (transfer->generated) {
        /* Замер сети не заменяет диагностику последней передачи из Flash. */
        Http_EndResponse(transfer->timing.socket, error == 0, error);
        return;
    }
    transfer->timing.complete = error == 0;
    transfer->timing.totalMs = HAL_GetTick() - transfer->timing.startedMs;
    transfer->timing.sequence = s_fileTiming.sequence == UINT32_MAX ? 1 : s_fileTiming.sequence + 1;
    s_fileTiming = transfer->timing;
    if (!error) {
        if (transfer->tag)
            *transfer->tag = (HttpFileTag){transfer->file.address, transfer->file.size,
                                           transfer->hash, true};
        LogWebRead(SF_OK);
    }
    Http_EndResponse(transfer->timing.socket, error == 0, error);
}

/**
 * @brief Проверяет завершение порции без задержки HTTP-опроса.
 * @param transfer Состояние передачи файла.
 * @param flags Регистр событий сокета.
 * @return true, если вся TX-память свободна.
 */
static bool Http_FileBatchReady(HttpFileTransfer *transfer, uint8_t flags)
{
    uint8_t sock = transfer->timing.socket;
    if (!transfer->acknowledged && (flags & Sn_IR_SENDOK)) {
        Http_RecordSendWait(transfer);
        transfer->phaseStarted = DWT_Cycles();
        setSn_IR(sock, Sn_IR_SENDOK);
        transfer->acknowledged = true;
    }
    if (!transfer->acknowledged) return false;

    if (getSn_TX_RD(sock) != transfer->cursor) {
        transfer->timing.txFreeUs += DWT_ElapsedUs(transfer->phaseStarted);
        ++transfer->timing.retries;
        Http_SendFileBatch(transfer);
        return false;
    }
    if (getSn_TX_FSR(sock) != transfer->capacity) return false;

    transfer->timing.txFreeUs += DWT_ElapsedUs(transfer->phaseStarted);
    transfer->waiting = false;
    transfer->queued = 0;
    return true;
}

/**
 * @brief Проверяет предыдущий SEND и при готовности запускает следующую порцию.
 * @param transfer Состояние передачи файла.
 */
static void Http_PumpFile(HttpFileTransfer *transfer)
{
    uint8_t sock = transfer->timing.socket;
    uint8_t flags = getSn_IR(sock);
    if (!Http_Connected(sock) || (flags & Sn_IR_TIMEOUT) ||
        (transfer->waiting && HAL_GetTick() - transfer->batchStartedMs >= 5000U)) {
        if (transfer->waiting) {
            if (transfer->acknowledged)
                transfer->timing.txFreeUs += DWT_ElapsedUs(transfer->phaseStarted);
            else Http_RecordSendWait(transfer);
        }
        Http_EndFile(transfer, SOCKERR_TIMEOUT);
        return;
    }
    if (transfer->waiting && !Http_FileBatchReady(transfer, flags)) return;

    if (!transfer->queued && transfer->offset == transfer->file.size) {
        Http_EndFile(transfer, 0);
        return;
    }

    /* Буфер принадлежит текущему вызову. После выхода данные остаются в TX W5500. */
    if (transfer->generated) memset(httpWorkspace.text, 'A', sizeof(httpWorkspace.text));
    while (transfer->queued < transfer->timing.batchLimit && transfer->offset < transfer->file.size) {
        uint16_t available = transfer->timing.batchLimit - transfer->queued;
        uint32_t remaining = transfer->file.size - transfer->offset;
        uint16_t count = available > sizeof(httpWorkspace.text) ? sizeof(httpWorkspace.text) : available;
        if (remaining < count) count = (uint16_t)remaining;
        if (transfer->generated) {
            Http_AppendFileData(transfer, httpWorkspace.text, count);
            continue;
        }
        uint32_t started = DWT_Cycles();
        SfStatus status = Sf_Read(&transfer->file, transfer->offset, httpWorkspace.text, count);
        transfer->timing.flashUs += DWT_ElapsedUs(started);
        if (status != SF_OK) {
            LogWebRead(status);
            Http_EndFile(transfer, SOCKERR_BUFFER);
            return;
        }
        Http_AppendFileData(transfer, httpWorkspace.text, count);
    }
    setSn_TX_WR(sock, transfer->cursor);
    transfer->batchStartedMs = HAL_GetTick();
    transfer->waiting = true;
    Http_SendFileBatch(transfer);
}
/**
 * @brief Открывает файл и подготавливает начало потокового ответа.
 * @param sock Номер аппаратного сокета W5500.
 * @param name Имя файла, поля или сервера.
 * @param index Признак главной страницы.
 * @param ifNoneMatch Тег файла из условного запроса.
 */
static void Http_ServeFile(uint8_t sock, const char *name, bool index, const char *ifNoneMatch)
{
    uint32_t startedMs = HAL_GetTick();
    SfFile file;
    SfStatus status = WebInstall_FileName(name) ? Sf_Open(name, &file) : SF_NOT_FOUND;
    if (status != SF_OK) {
        if (status == SF_IO || status == SF_CORRUPT) LogWebRead(status);
        if (index) Http_RedirectInstall(sock);
        else Http_Text(sock, "404 Not Found", "Файл не найден.");
        return;
    }

    const char *type = Http_FileType(name);
    char *buffer = httpWorkspace.text;
    uint16_t count = file.size > sizeof(httpWorkspace.text) ? sizeof(httpWorkspace.text) : (uint16_t)file.size;
    uint32_t firstReadUs = 0;
    if (count) {
        uint32_t started = DWT_Cycles();
        status = Sf_Read(&file, 0, buffer, count);
        firstReadUs = DWT_ElapsedUs(started);
        if (status != SF_OK) {
            LogWebRead(status);
            if (index) Http_RedirectInstall(sock);
            else Http_Text(sock, "503 Service Unavailable", "Ошибка чтения Flash.");
            return;
        }
    }

    /* Первый ответ одновременно вычисляет тег без повторного чтения файла. */
    HttpFileTag *tag = &s_fileTags[(file.address ^ (file.address >> 8)) % 4U];
    bool known = tag->valid && tag->address == file.address && tag->size == file.size;
    char etag[24] = "";
    if (known) snprintf_(etag, sizeof(etag), "W/\"%08lx-%08lx\"",
                         (unsigned long)tag->hash, (unsigned long)file.size);
    if (!strcmp(ifNoneMatch, "*") || (known && !strcmp(ifNoneMatch, etag))) {
        char cached[128];
        snprintf_(cached, sizeof(cached),
                  "HTTP/1.1 304 Not Modified\r\nCache-Control: no-cache\r\n%s%s%sConnection: close\r\n\r\n",
                  known ? "ETag: " : "", etag, known ? "\r\n" : "");
        Http_Print(sock, cached);
        return;
    }

    char header[240];
    uint16_t batch = (uint16_t)snprintf_(header, sizeof(header),
             "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %lu\r\n"
             "Cache-Control: no-cache\r\n%s%s%sX-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n",
             type, (unsigned long)file.size, known ? "ETag: " : "", etag, known ? "\r\n" : "");
    uint16_t capacity = getSn_TxMAX(sock);
    uint16_t batchLimit = capacity;
    uint16_t mss = 0;
    if (sock == HTTP_SOCK_SECONDARY) {
        mss = (uint16_t)getSn_MSSR(sock);
        uint32_t twoSegments = 2UL * mss;

        /* Полная порция содержит два TCP-сегмента с учётом заголовка HTTP. */
        if (mss && twoSegments >= batch && twoSegments <= capacity)
            batchLimit = (uint16_t)twoSegments;
    }

    if (!Http_Connected(sock) || batch >= sizeof(header) || batch > batchLimit) {
        s_responseError = SOCKERR_SOCKSTATUS;
        return;
    }

    HttpFileTransfer *transfer = &s_fileTransfers[sock];
    memset(transfer, 0, sizeof(*transfer));
    transfer->file = file;
    transfer->tag = known ? NULL : tag;
    transfer->hash = 2166136261U;
    transfer->capacity = capacity;
    transfer->cursor = getSn_TX_WR(sock);
    transfer->timing.bytes = file.size;
    transfer->timing.startedMs = startedMs;
    transfer->timing.flashUs = firstReadUs;
    transfer->timing.socket = sock;
    transfer->timing.mss = mss;
    transfer->timing.batchLimit = batchLimit;
    transfer->active = true;
    Http_AppendFileBatch(transfer, (uint8_t *)header, batch);
    uint16_t available = batchLimit - batch;
    if (count > available) count = available;
    if (count) Http_AppendFileData(transfer, buffer, count);
}
/**
 * @brief Добавляет порционную отдачу тестовых данных без чтения файла.
 * @param sock Номер сокета диагностического запроса.
 */
void Http_StartThroughput(uint8_t sock)
{
    enum { BODY_BYTES = 1024UL * 1024UL };
    for (unsigned i = 0; i < 2; ++i) {
        if (s_fileTransfers[i].active && s_fileTransfers[i].generated) {
            Http_Text(sock, "503 Service Unavailable", "Замер скорости уже запущен.");
            return;
        }
    }

    /* После выбора маршрута строка запроса больше не нужна. */
    char *header = httpWorkspace.text;
    int length = snprintf_(header, sizeof(httpWorkspace.text),
        "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: %lu\r\n"
        "Cache-Control: no-store, no-transform\r\nConnection: close\r\n\r\n", (unsigned long)BODY_BYTES);
    uint16_t capacity = getSn_TxMAX(sock);
    if (length <= 0 || (size_t)length >= sizeof(httpWorkspace.text) || length > capacity) {
        s_responseError = SOCKERR_BUFFER;
        return;
    }

    /* Используем тот же опрос SENDOK и частичной отправки, что для файлов. */
    HttpFileTransfer *transfer = &s_fileTransfers[sock];
    memset(transfer, 0, sizeof(*transfer));
    transfer->file.size = BODY_BYTES;
    transfer->capacity = capacity;
    transfer->cursor = getSn_TX_WR(sock);
    transfer->timing.socket = sock;
    transfer->timing.batchLimit = capacity;
    if (sock == HTTP_SOCK_SECONDARY) {
        uint32_t twoSegments = 2UL * getSn_MSSR(sock);
        if (twoSegments >= (uint32_t)length && twoSegments <= capacity)
            transfer->timing.batchLimit = (uint16_t)twoSegments;
    }
    transfer->generated = true;
    transfer->active = true;
    Http_AppendFileBatch(transfer, (uint8_t *)header, (uint16_t)length);
}

/** Форматирует замеры последней передачи файла из Flash. */
void Http_FileTimingReport(uint8_t sock)
{
    snprintf_(httpWorkspace.text, sizeof(httpWorkspace.text),
              "{\"sequence\":%lu,\"socket\":%u,\"bytes\":%lu,\"complete\":%u,\"totalMs\":%lu,"
              "\"flashUs\":%lu,\"spiUs\":%lu,\"sendOkUs\":%lu,\"txFreeUs\":%lu,"
              "\"maxSendOkUs\":%lu,\"sends\":%lu,\"retries\":%lu,\"mss\":%u,\"batchLimit\":%u}",
              (unsigned long)s_fileTiming.sequence, (unsigned)s_fileTiming.socket,
              (unsigned long)s_fileTiming.bytes, (unsigned)s_fileTiming.complete,
              (unsigned long)s_fileTiming.totalMs, (unsigned long)s_fileTiming.flashUs,
              (unsigned long)s_fileTiming.spiUs, (unsigned long)s_fileTiming.sendOkUs,
              (unsigned long)s_fileTiming.txFreeUs, (unsigned long)s_fileTiming.maxSendOkUs,
                            (unsigned long)s_fileTiming.sends, (unsigned long)s_fileTiming.retries,
              (unsigned)s_fileTiming.mss, (unsigned)s_fileTiming.batchLimit);
    Http_Print(sock, httpWorkspace.text);
}

/**
 * @brief Выбирает обработчик HTTP-запроса и отправляет ответ.
 * @param sock Номер аппаратного сокета W5500.
 * @param headerLength Длина заголовков, байт, или ошибка HTTP_HEADER_*.
 * @param uptimeSeconds Время работы устройства, с.
 */
static void Http_HandleRequest(uint8_t sock, int16_t headerLength, uint32_t uptimeSeconds)
{
    if (headerLength == HTTP_HEADER_TOO_LARGE) {
        Http_Text(sock, "431 Request Header Fields Too Large", "Заголовки HTTP слишком велики.");
        return;
    }
    HttpRequest request = {0};
    if (headerLength <= 0 || !Http_ReadRequest(sock, (uint16_t)headerLength, &request)) {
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
    if (request.post && request.hasLength && request.length > getSn_RX_RSR(sock)) {
        HttpBodyKind kind = HTTP_BODY_NONE;
        if (!strcmp(path, "/api/settings") && request.settingsContent &&
            request.length < 512U && !WebInstall_Active()) kind = HTTP_BODY_SETTINGS;
        if (!strcmp(path, "/install/start") && request.begin &&
            request.length < WEB_INSTALL_MANIFEST_LIMIT && !WebInstall_Active())
            kind = HTTP_BODY_MANIFEST;
        if (kind != HTTP_BODY_NONE) {
            uint32_t now = HAL_GetTick();
            s_body[sock] = (HttpBodyState){ kind, request.length, now, now, getSn_RX_RSR(sock) };
            return;
        }
    }
    if (!request.post && !strcmp(path, "/install")) Http_InstallPage(sock);
    else if (!strncmp(path, "/install/", 9)) Http_InstallRequest(sock, &request);
    else if (!strncmp(path, "/api/", 5)) {
        Http_ApiDispatch(sock, &request, uptimeSeconds);
    }
    else if (!request.post && !strcmp(path, "/legacy") && !WebInstall_Active())
        Http_LegacyPage(sock);
    else if (!request.post && !strcmp(path, "/")) {
        if (WebInstall_Installed()) Http_ServeFile(sock, "index.html", true, request.ifNoneMatch);
        else Http_RedirectInstall(sock);
    } else if (!request.post && WebInstall_Installed()) Http_ServeFile(sock, path + 1, false, request.ifNoneMatch);
    else Http_Text(sock, "404 Not Found", "Страница не найдена.");
}

/**
 * @brief Открывает сокет и проверяет, полностью ли получены заголовки.
 * @param sock Номер аппаратного сокета W5500.
 * @return Длина заголовков, байт, или результат HTTP_HEADER_*.
 */
static int16_t Http_PrepareSocket(uint8_t sock)
{
    uint8_t state = getSn_SR(sock);
    if (s_closing[sock]) {
        if (state != SOCK_CLOSED && HAL_GetTick() - s_idleSince[sock] < 5000U)
            return HTTP_HEADER_PENDING;
        close(sock);
        s_closing[sock] = false;
        state = SOCK_CLOSED;
    }
    if (state == SOCK_CLOSED) {
        s_headerScan[sock] = (HttpHeaderScan){0};
        s_idle[sock] = false;
        int8_t result = socket(sock, Sn_MR_TCP, HTTP_PORT, SF_IO_NONBLOCK);
        AppDiag_Observe(&s_httpOpen, APP_DIAG_EVENT_HTTP_OPEN,
                        result == sock ? APP_DIAG_OK : APP_DIAG_NET_SOCKET, (uint32_t)result);
        if (result != sock) return HTTP_HEADER_PENDING;
        state = SOCK_INIT;
    }
    if (state == SOCK_INIT) {
        int8_t result = listen(sock);
        AppDiag_Observe(&s_httpListen, APP_DIAG_EVENT_HTTP_LISTEN,
                        result == SOCK_OK ? APP_DIAG_OK : APP_DIAG_NET_SOCKET, (uint32_t)result);
        return HTTP_HEADER_PENDING;
    }
    if (state != SOCK_ESTABLISHED && state != SOCK_CLOSE_WAIT) return HTTP_HEADER_PENDING;

    uint16_t available = getSn_RX_RSR(sock);
    if (available || s_headerScan[sock].scanned || state == SOCK_CLOSE_WAIT) {
        s_idle[sock] = false;
        return Http_ScanHeaders(sock, available, state == SOCK_CLOSE_WAIT);
    }
    uint32_t now = HAL_GetTick();
    if (!s_idle[sock]) {
        s_idle[sock] = true;
        s_idleSince[sock] = now;
    } else if (now - s_idleSince[sock] >= 5000U) {
        close(sock);
        s_idle[sock] = false;
    }
    return HTTP_HEADER_PENDING;
}

/**
 * @brief Обрабатывает запрос с полученными заголовками или отправляет ошибку.
 * @param sock Номер аппаратного сокета W5500.
 * @param headerLength Длина заголовков, байт, или ошибка HTTP_HEADER_*.
 * @param uptimeSeconds Время работы устройства, с.
 */
static void Http_ServiceSocket(uint8_t sock, int16_t headerLength, uint32_t uptimeSeconds)
{
    s_headerScan[sock] = (HttpHeaderScan){0};
    Http_PrepareResponse(sock);
    Http_HandleRequest(sock, headerLength, uptimeSeconds);
    if (!s_fileTransfers[sock].active && !s_body[sock].kind)
        Http_FinishResponse(sock);
}
static void Http_PumpBody(uint8_t sock, uint32_t uptimeSeconds)
{
    HttpBodyState *body = &s_body[sock];
    uint32_t now = HAL_GetTick();
    uint16_t available = getSn_RX_RSR(sock);
    bool file = body->kind == HTTP_BODY_FILE;
    bool connected = Http_Connected(sock);
    if (!file && available > body->available) {
        body->available = available;
        body->progress = now;
    }
    Http_PrepareResponse(sock);

    if (!connected || now - body->progress >= 5000U || now - body->started >= 115000U ||
        (getSn_SR(sock) == SOCK_CLOSE_WAIT && available < body->remaining)) {
        if (file) WebInstall_Abort();
        if (connected) Http_Text(sock, "408 Request Timeout", "Тело запроса получено не полностью.");
    } else if (file) {
        uint16_t count = available;
        if (count > HTTP_UPLOAD_CHUNK) count = HTTP_UPLOAD_CHUNK;
        if (count > body->remaining) count = (uint16_t)body->remaining;
        if (count) {
            char *buffer = Http_UploadScratch();
            if (recv(sock, (uint8_t *)buffer, count) != count || !WebInstall_Write(buffer, count)) {
                WebInstall_Abort();
                Http_Text(sock, "500 Internal Server Error", "Ошибка записи файла.");
                goto finished;
            }
            body->remaining -= count;
            body->progress = now;
        }
        if (body->remaining) return;
        if (WebInstall_EndFile(now)) Http_Text(sock, "200 OK", "OK");
        else {
            WebInstall_Abort();
            Http_Text(sock, "500 Internal Server Error", "Ошибка завершения записи файла.");
        }
    } else {
        if (available < body->remaining) return;
        HttpRequest request = { .post = true, .hasLength = true, .length = body->remaining };
        if (body->kind == HTTP_BODY_MANIFEST) {
            request.begin = true;
            Http_InstallStart(sock, &request);
        } else {
            char path[] = "/api/settings";
            request.path = path;
            request.settingsContent = true;
            Http_ApiDispatch(sock, &request, uptimeSeconds);
        }
    }

finished:
    *body = (HttpBodyState){0};
    Http_FinishResponse(sock);
}
bool Http_Poll(uint32_t uptimeSeconds)
{
    for (uint8_t sock = HTTP_SOCK; sock <= HTTP_SOCK_SECONDARY; ++sock) {
        if (s_dynamic[sock].waiting) Http_PollResponse(sock);
    }
    /* Обрабатываем новые запросы перед следующим чтением порций из Flash. */
    for (uint8_t sock = HTTP_SOCK; sock <= HTTP_SOCK_SECONDARY; ++sock) {
        if (s_fileTransfers[sock].active || s_body[sock].kind || s_dynamic[sock].waiting) continue;
        int16_t headerLength = Http_PrepareSocket(sock);
        if (headerLength != HTTP_HEADER_PENDING) Http_ServiceSocket(sock, headerLength, uptimeSeconds);
    }
    for (uint8_t sock = HTTP_SOCK; sock <= HTTP_SOCK_SECONDARY; ++sock) {
        if (s_body[sock].kind) Http_PumpBody(sock, uptimeSeconds);
        if (s_fileTransfers[sock].active) Http_PumpFile(&s_fileTransfers[sock]);
    }
    return Http_HasFileTransfers() || s_body[HTTP_SOCK].kind || s_body[HTTP_SOCK_SECONDARY].kind ||
           s_dynamic[HTTP_SOCK].waiting || s_dynamic[HTTP_SOCK_SECONDARY].waiting;
}
