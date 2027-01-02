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

/** Формирует встроенную HTML-страницу состояния и графиков. */

#include <string.h>
#include "../Lib/EmbeddedLib/printf.h"
#include "http_internal.h"
#include "network.h"
#include "control.h"
#include "persistence.h"
#include "str_utils.h"
#include "web_pages.h"

/**
 * @brief Отправляет HTML-поле ввода.
 * @param sock Номер аппаратного сокета W5500.
 * @param label Подпись отображаемого элемента.
 * @param name Имя файла, поля или сервера.
 * @param val Строка для обработки или передачи.
 * @param len Число обрабатываемых элементов или байтов.
 * @param pattern Шаблон проверки поля HTML.
 */
static void Http_InputText(uint8_t sock, const char *label, const char *name,
                           const char *val, int len, const char *pattern)
{
    char tmp[8];
    snprintf_(httpWorkspace.text, sizeof(httpWorkspace.text),
             "<label class=\"setting-row\"><span>%s</span><input maxlength=\"16\" name=\"%s\" required size=\"%s\" type=\"text\" value=\"%s\" pattern=\"%s\"></label>",
             label, name, AppItoa(tmp, len), val, pattern);
    Http_Print(sock, httpWorkspace.text);
}

/**
 * @brief Отправляет HTML-флажок настройки.
 * @param sock Номер аппаратного сокета W5500.
 * @param label Подпись отображаемого элемента.
 * @param name Имя файла, поля или сервера.
 * @param checked Требуемое состояние флага.
 */
static void Http_InputCheckbox(uint8_t sock, const char *label, const char *name, bool checked)
{
    snprintf_(httpWorkspace.text, sizeof(httpWorkspace.text),
             "<label class=\"setting-row\"><span>%s</span><input name=\"%s\" type=\"checkbox\"%s></label>",
             label, name, checked ? " checked" : "");
    Http_Print(sock, httpWorkspace.text);
}

/**
 * @brief Отправляет форму выбора режима.
 * @param sock Номер аппаратного сокета W5500.
 * @param config Настройки для заполнения формы.
 */
static void Http_PrintModeForm(uint8_t sock, const type_setting_eeprom *config)
{
    Http_Print(sock, "<section class=\"card toolbar\"><form action=\"/get\" method=\"get\" class=\"toolbar\"><label for=\"mode\">Режим работы</label><select id=\"mode\" name=\"mode\">");
    for (uint8_t i = 0; i < APP_NUM_SETTING; ++i)
    {
        snprintf_(httpWorkspace.text, sizeof(httpWorkspace.text), "<option value=\"%u\"%s>%s</option>",
                 (unsigned)i, i == config->mode ? " selected" : "", AppModeNames[i]);
        Http_Print(sock, httpWorkspace.text);
    }
    Http_Print(sock, "</select><button name=\"send\" value=\">>\">Применить</button>");
    Http_Print(sock, "<label class=\"toggle\"><input name=\"QUICK\" type=\"checkbox\" value=\"on\"");
    Http_Print(sock, APP_GETBIT(config->flag, fFULL_WEB) ? " checked> Показать настройки</label>" : "> Показать настройки</label>");
    Http_Print(sock, "</form></section>");
}

/**
 * @brief Форматирует значение в сотых долях.
 * @param out Буфер результата.
 * @param size Размер буфера в байтах.
 * @param value Обрабатываемое значение.
 */
static void Http_FormatHundredths(char *out, size_t size, int16_t value)
{
    long magnitude = value < 0 ? -(long)value : (long)value;
    snprintf_(out, size, "%s%lu.%02lu", value < 0 ? "-" : "",
             (unsigned long)(magnitude / 100L), (unsigned long)(magnitude % 100L));
}

/**
 * @brief Отправляет карточку показаний датчика.
 * @param sock Номер аппаратного сокета W5500.
 * @param place Подпись места измерения.
 * @param className CSS-класс карточки.
 * @param temp Температура в единицах вызывающего кода.
 * @param humidity Влажность в единицах вызывающего кода.
 * @param absoluteHumidity Абсолютная влажность, 0,01 г/м³.
 */
static void Http_PrintSensorCard(uint8_t sock, const char *place, const char *className,
                                 int16_t temp, int16_t humidity, int16_t absoluteHumidity)
{
    char value[16];
    snprintf_(httpWorkspace.text, sizeof(httpWorkspace.text), "<article class=\"card sensor %s\"><h2>%s</h2><div class=\"values\">", className, place);
    Http_Print(sock, httpWorkspace.text);
    Http_FormatHundredths(value, sizeof(value), temp);
    Http_Print(sock, "<div class=\"metric\"><span>Температура</span><strong>");
    Http_Print(sock, value);
    Http_Print(sock, " °C</strong></div>");
    Http_FormatHundredths(value, sizeof(value), humidity);
    Http_Print(sock, "<div class=\"metric\"><span>Влажность</span><strong>");
    Http_Print(sock, value);
    Http_Print(sock, " %</strong></div>");
    Http_FormatHundredths(value, sizeof(value), absoluteHumidity);
    Http_Print(sock, "<div class=\"metric\"><span>Абс. влажность</span><strong>");
    Http_Print(sock, value);
    Http_Print(sock, " г/м³</strong></div></div></article>");
}

/**
 * @brief Округляет значение вниз до шага.
 * @param value Обрабатываемое значение.
 * @param step Шаг округления.
 * @return Округлённое значение.
 */
static int32_t Http_FloorToStep(int32_t value, int32_t step)
{
    int32_t quotient = value / step;
    if (value < 0 && value % step != 0) { --quotient; }
    return quotient * step;
}

/**
 * @brief Округляет значение вверх до шага.
 * @param value Обрабатываемое значение.
 * @param step Шаг округления.
 * @return Округлённое значение.
 */
static int32_t Http_CeilToStep(int32_t value, int32_t step)
{
    int32_t quotient = value / step;
    if (value > 0 && value % step != 0) { ++quotient; }
    return quotient * step;
}

/**
 * @brief Определяет диапазон оси графика по истории.
 * @param revision Версия закреплённой истории.
 * @param temperature true для температуры, false для влажности.
 * @param minimum Граница диапазона значений.
 * @param maximum Граница диапазона значений.
 */
static void Http_ChartRange(uint32_t revision, bool temperature,
                            int32_t *minimum, int32_t *maximum)
{
    *minimum = temperature ? -2500 : 0;
    *maximum = temperature ? 2500 : 3000;
    int32_t low = INT16_MAX;
    int32_t high = INT16_MIN;
    for (unsigned i = 0; i < APP_CHART_POINT; ++i)
    {
        AppHistoryPoint sample;
        if (!AppHistory_Read(revision, i, &sample)) { return; }
        const AppHistoryPoint *point = &sample;
        if (!(point->validity & APP_HISTORY_RECORDED)) { continue; }
        const int16_t values[] = {temperature ? point->tempIn : point->absIn,
                                  temperature ? point->tempOut : point->absOut};
        for (unsigned sensor = 0; sensor < 2; ++sensor)
        {
            if (!(point->validity & (sensor == 0 ? APP_HISTORY_IN_VALID : APP_HISTORY_OUT_VALID))) { continue; }
            if (values[sensor] < low) { low = values[sensor]; }
            if (values[sensor] > high) { high = values[sensor]; }
        }
    }
    if (temperature && low <= high)
    {
        *minimum = Http_FloorToStep(low, 1000);
        *maximum = Http_CeilToStep(high, 1000);
        if (*minimum == *maximum) { *minimum -= 1000; *maximum += 1000; }
    }
    else if (!temperature)
    {
        *minimum = 0;
        *maximum = Http_CeilToStep(high, 500);
        if (*maximum < 3000) { *maximum = 3000; }
    }
    else
    {
        *minimum = -2500;
        *maximum = 2500;
    }
}

/**
 * @brief Отправляет сетку и подписи графика.
 * @param sock Номер аппаратного сокета W5500.
 * @param temperature true для температуры, false для влажности.
 * @param minValue Граница диапазона значений.
 * @param maxValue Граница диапазона значений.
 */
static void Http_PrintChartGrid(uint8_t sock, bool temperature,
                                int32_t minValue, int32_t maxValue)
{
    char label[32];
    Http_Print(sock, "<svg viewBox=\"0 0 560 230\" role=\"img\" aria-label=\"");
    Http_Print(sock, temperature ? "Температура за 10 часов\"><path class=\"grid\"" : "Абсолютная влажность за 10 часов\"><path class=\"grid\"");
    Http_Print(sock, " d=\"M45 30H540M45 62H540M45 94H540M45 126H540M45 158H540M45 190H540\"/><g class=\"axis\">");
    for (unsigned tick = 0; tick <= 5; ++tick)
    {
        int32_t value = minValue + ((maxValue - minValue) * (int32_t)tick) / 5;
        int y = 194 - (int)(tick * 32U);
        if (temperature) { snprintf_(label, sizeof(label), "%ld °C", (long)(value / 100L)); }
        else { snprintf_(label, sizeof(label), "%ld г/м³", (long)(value / 100L)); }
        snprintf_(httpWorkspace.text, sizeof(httpWorkspace.text),
                  "<text x=\"5\" y=\"%d\">%s</text>", y, label);
        Http_Print(sock, httpWorkspace.text);
    }
    Http_Print(sock, "</g>");
    Http_Print(sock, "<path class=\"grid\" d=\"M45 30V190M169 30V190M293 30V190M417 30V190M540 30V190\"/><g class=\"axis\"><text x=\"42\" y=\"216\">10 ч назад</text><text x=\"270\" y=\"216\">5 ч</text><text x=\"510\" y=\"216\">Сейчас</text></g>");
}

/**
 * @brief Отправляет линию показаний на графике.
 * @param sock Номер аппаратного сокета W5500.
 * @param revision Версия закреплённой истории.
 * @param temperature true для температуры, false для влажности.
 * @param inside Признак отображения внутренних показаний.
 * @param minValue Граница диапазона значений.
 * @param maxValue Граница диапазона значений.
 */
static void Http_PrintChartLine(uint8_t sock, uint32_t revision,
                                bool temperature, bool inside,
                                int32_t minValue, int32_t maxValue)
{
    size_t used = 0;
    char *text = httpWorkspace.text;
    const size_t capacity = sizeof(httpWorkspace.text);
    uint8_t required = APP_HISTORY_RECORDED | (inside ? APP_HISTORY_IN_VALID : APP_HISTORY_OUT_VALID);
    bool connected = false;
    Http_Print(sock, inside ? "<path class=\"inside\" d=\"" : "<path class=\"outside\" d=\"");

    for (unsigned i = 0; i < APP_CHART_POINT; ++i)
    {
        AppHistoryPoint sample;
        if (!AppHistory_Read(revision, i, &sample)) { return; }
        const AppHistoryPoint *point = &sample;
        if ((point->validity & required) != required)
        {
            connected = false;
            continue;
        }
        int32_t value;
        if (temperature) { value = inside ? point->tempIn : point->tempOut; }
        else { value = inside ? point->absIn : point->absOut; }
        if (value < minValue) { value = minValue; }
        if (value > maxValue) { value = maxValue; }
        int x = 45 + (int)((i * 495U) / (APP_CHART_POINT - 1U));
        int y = 190 - (int)(((value - minValue) * 160) / (maxValue - minValue));
        if (capacity - used < 32U)
        {
            if (!Http_Send(sock, text, (uint16_t)used)) return;
            used = 0;
        }

        used += (size_t)snprintf_(text + used, capacity - used, "%c%d,%d%s",
                                  connected ? 'L' : 'M', x, y, connected ? "" : "h0");
        connected = true;
    }
    if (used && !Http_Send(sock, text, (uint16_t)used)) return;
    Http_Print(sock, "\"/>");
}

/**
 * @brief Отправляет график выбранной величины.
 * @param sock Номер аппаратного сокета W5500.
 * @param revision Версия закреплённой истории.
 * @param temperature true для температуры, false для влажности.
 * @param title Подпись отображаемого элемента.
 */
static void Http_PrintChart(uint8_t sock, uint32_t revision,
                            bool temperature, const char *title)
{
    int32_t minValue;
    int32_t maxValue;
    Http_ChartRange(revision, temperature, &minValue, &maxValue);
    snprintf_(httpWorkspace.text, sizeof(httpWorkspace.text),
              "<article class=\"card chart\"><h3>%s</h3><div class=\"legend\"><span style=\"color:#d92f43\">● Подвал</span><span style=\"color:#1976e8\">● Улица</span></div>", title);
    Http_Print(sock, httpWorkspace.text);
    Http_PrintChartGrid(sock, temperature, minValue, maxValue);
    Http_PrintChartLine(sock, revision, temperature, true, minValue, maxValue);
    Http_PrintChartLine(sock, revision, temperature, false, minValue, maxValue);
    Http_Print(sock, "</svg></article>");
}

/**
 * @brief Отправляет данные обновления страницы.
 * @param sock Номер аппаратного сокета W5500.
 * @param status Код состояния операции.
 * @param configFlags Битовые флаги настроек.
 */
static void Http_UpdateData(uint8_t sock, const AppStatus *status, uint16_t configFlags, bool history)
{
    char value[16];
    Http_Print(sock, "<section class=\"readings\">");
    Http_PrintSensorCard(sock, "Подвал", "basement", status->tempIn, status->relIn, status->absIn);
    Http_PrintSensorCard(sock, "Улица", "street", status->tempOut, status->relOut, status->absOut);
    Http_Print(sock, "</section><section class=\"charts\">");
    /* Закрепляем обе диаграммы одним снимком истории. */
    if (history)
    {
        uint32_t revision = AppHistory_Revision();
        Http_PrintChart(sock, revision, true, "Температура (история)");
        Http_PrintChart(sock, revision, false, "Абс. влажность (история)");

    }
    Http_Print(sock, "</section><section class=\"card errors\"><b>Ошибки датчиков</b>");
    if (status->inErr == 0) { Http_Print(sock, "<span class=\"ok\">Подвал DHT22: OK</span>"); }
    else { Http_Print(sock, "<span class=\"fault\">Подвал DHT22: "); Http_Print(sock, AppUint8ToHex(value, status->inErr)); Http_Print(sock, "</span>"); }
    if (status->outErr == 0) { Http_Print(sock, "<span class=\"ok\">Улица DHT22: OK</span>"); }
    else { Http_Print(sock, "<span class=\"fault\">Улица DHT22: "); Http_Print(sock, AppUint8ToHex(value, status->outErr)); Http_Print(sock, "</span>"); }
    if (APP_GETBIT(status->flags, TEST_BIT)) { Http_Print(sock, "<span class=\"ok\">Вентилятор: исправен</span>"); }
    else { Http_Print(sock, "<span class=\"fault\">Вентилятор: неисправность</span>"); }
    if (APP_GETBIT(configFlags, fFULL_WEB))
    {
        snprintf_(httpWorkspace.text, sizeof(httpWorkspace.text), "<span>Ошибок чтения: подвал %lu, улица %lu</span>",
                 (unsigned long)status->numErrIn, (unsigned long)status->numErrOut);
        Http_Print(sock, httpWorkspace.text);
    }
    Http_Print(sock, "<details><summary>Расшифровка кодов DHT22</summary><small>0x10 — нет начального низкого импульса; 0x11 — нет высокого импульса; 0x12 — нет старта передачи данных; 0x13 — ошибка сигнала чтения; 0x14 — нет конца кадра; 0x15 — неверная контрольная сумма; 0x16 — нулевые температура и влажность; 0x17 — вывод датчика не настроен.</small></details>");
    Http_Print(sock, "</section>");
}

/**
 * @brief Отправляет встроенную страницу состояния и настроек.
 * @param sock Номер аппаратного сокета W5500.
 */
typedef struct {
    type_setting_eeprom config;
    AppStatus status;
    uint8_t ip[4];
    bool history;
    bool rebootFailed;
    bool saveFailed;
} HttpLegacySnapshot;

static HttpLegacySnapshot s_legacy[2];

static void Http_RenderLegacy(uint8_t sock)
{
    const HttpLegacySnapshot *snapshot = &s_legacy[sock];
    const type_setting_eeprom *config = &snapshot->config;
    const AppStatus *status = &snapshot->status;
    char address[16];
    Http_Println(sock, "HTTP/1.1 200 OK");
    Http_Println(sock, "Content-Type: text/html; charset=utf-8");
    Http_Println(sock, "Connection: close");
    if (APP_GETBIT(config->flag, fUPDATE)) { Http_Println(sock, "Refresh:60"); }
    Http_Println(sock, "");

    Http_Print(sock, indexMain0);
    Http_Print(sock, "<span class=\"badge\">Вентилятор: <b class=\"");
    Http_Print(sock, APP_GETBIT(status->flags, FAN_BIT) ? "good\">Включён</b></span>" : "bad\">Выключен</b></span>");
    Http_Print(sock, "<span class=\"badge\">Сеть: <b class=\"");
    Http_Print(sock, status->linkUp ? "good\">Подключена</b></span>" : "bad\">Нет связи</b></span>");
    Http_Print(sock, "<span class=\"badge\">IP: <b>");


    Http_Print(sock, AppIpToString(address, snapshot->ip));
    Http_Print(sock, "</b></span><span class=\"badge\">MAC: <b>");
    for (unsigned i = 0; i < 6; ++i)
    {
        Http_Print(sock, AppUint8ToHex(address, NetworkMac[i]) + 2);
        if (i != 5) { Http_Print(sock, ":"); }
    }
    Http_Print(sock, "</b></span>");
    snprintf_(httpWorkspace.text, sizeof(httpWorkspace.text), "<span class=\"badge\">Прошивка: <b>v%d</b></span>", APP_VERSION);
    Http_Print(sock, httpWorkspace.text);
    Http_Print(sock, status->inErr == 0 && status->outErr == 0
        ? "<span class=\"badge good\">Датчики: OK</span>"
        : "<span class=\"badge bad\">Есть ошибки датчиков</span>");
    Http_Print(sock, indexMain1);

    if (snapshot->rebootFailed)
    {
        Http_Print(sock, "<p class=\"bad\">Перезапуск отменён из-за ошибки записи во Flash. Повторите команду.</p>");
    }
    if (snapshot->saveFailed)
    {
        Http_Print(sock, "<p class=\"bad\">Ошибка записи настроек во Flash. Устройство повторит сохранение.</p>");
    }
    Http_PrintModeForm(sock, config);
    Http_UpdateData(sock, status, config->flag, snapshot->history);

    if (APP_GETBIT(config->flag, fFULL_WEB))
    {
        Http_Print(sock, "<section class=\"card settings\"><h2>Настройки</h2><form action=\"/get\" method=\"get\"><div class=\"settings-grid\">");

        Http_Print(sock, "<div class=\"group\"><h3>Сеть</h3>");
        Http_InputCheckbox(sock, "Получение настроек по DHCP", "DHCP", APP_GETBIT(config->flag, fDHCP));
        Http_InputText(sock, "IP адрес", "IP", AppIpToString(address, config->ip), 16, "\\d{1,3}\\.\\d{1,3}\\.\\d{1,3}\\.\\d{1,3}");
        Http_InputText(sock, "DNS", "DNS", AppIpToString(address, config->dns), 16, "\\d{1,3}\\.\\d{1,3}\\.\\d{1,3}\\.\\d{1,3}");
        Http_InputText(sock, "Шлюз", "gateway", AppIpToString(address, config->gateway), 16, "\\d{1,3}\\.\\d{1,3}\\.\\d{1,3}\\.\\d{1,3}");
        Http_InputText(sock, "Маска подсети", "mask", AppIpToString(address, config->mask), 16, "\\d{1,3}\\.\\d{1,3}\\.\\d{1,3}\\.\\d{1,3}");
        Http_Print(sock, "</div><div class=\"group\"><h3>Опции</h3>");
        Http_InputCheckbox(sock, "Обновление времени по NTP", "NTP", APP_GETBIT(config->flag, fNTP));
        Http_InputCheckbox(sock, "Обновлять страницу раз в 60 секунд", "UPDATE", APP_GETBIT(config->flag, fUPDATE));
        Http_InputCheckbox(sock, "Повернуть дисплей на 180°", "TFT_180", APP_GETBIT(config->flag, fTFT_180));
        Http_InputCheckbox(sock, "Выключить дисплей", "TFT_OFF", APP_GETBIT(config->flag, fTFT_OFF));
        Http_InputCheckbox(sock, "Переинициализировать дисплей каждый час", "TFT_RST", APP_GETBIT(config->flag, fTFT_RST));
        Http_InputCheckbox(sock, "Включить звуковой сигнал", "BEEP", APP_GETBIT(config->flag, fBEEP));
        Http_InputCheckbox(sock, "Программный сброс осушителя", "RST", false);

        Http_Print(sock, "</div><div class=\"group\"><h3>Датчик тока ACS758</h3>");
        Http_InputCheckbox(sock, "Ежедневный тест вентилятора", "TEST", APP_GETBIT(config->flag, fTEST));
        Http_InputCheckbox(sock, "Автоопределение смещения нуля", "AUTO", APP_GETBIT(config->flag, fAUTO));
        {
            char arg[8];
            Http_InputText(sock, "Смещение нуля (мВ)", "CONST", AppItoa(arg, config->constACS758), 4, "\\d{1,4}");
            Http_InputText(sock, "Минимальный ток при тесте (мА)", "CurMin", AppItoa(arg, config->CurMin), 4, "\\d{1,4}");
            char current[16];
            if (status->currentValid) { snprintf_(current, sizeof(current), "%u мА", (unsigned)status->current); }
            else { strcpy(current, "—"); }
            snprintf_(httpWorkspace.text, sizeof(httpWorkspace.text), "<p>Текущий ток: <b>%s</b><br>Смещение: <b>%u мВ</b></p>",
                     current, (unsigned)(status->offset / 10U));
            Http_Print(sock, httpWorkspace.text);
        }

        Http_Print(sock, "</div><div class=\"group\"><h3>Поправки DHT22</h3>");
        {
            char arg[8];
            Http_InputText(sock, "Температура подвала (сотые °C)", "eTIN", AppItoa(arg, config->eTIN), 4, "-?[0-9]{1,3}");
            Http_InputText(sock, "Температура улицы (сотые °C)", "eTOUT", AppItoa(arg, config->eTOUT), 4, "-?[0-9]{1,3}");
            Http_InputText(sock, "Влажность подвала (сотые %)", "eHIN", AppItoa(arg, config->eHIN), 4, "-?[0-9]{1,3}");
            Http_InputText(sock, "Влажность улицы (сотые %)", "eHOUT", AppItoa(arg, config->eHOUT), 4, "-?[0-9]{1,3}");
            Http_InputText(sock, "Окно усреднения (1–10 замеров)", "AVG", AppItoa(arg, config->averageWindow), 2, "([1-9]|10)");
        }
        Http_Print(sock, "</div></div><div class=\"save-row\"><button class=\"save\" type=\"submit\" name=\"send\" value=\"Apply\">Сохранить настройки</button></div></form></section>");
    }

    Http_Print(sock, "<footer class=\"foot\">Осушитель 2.5</footer>");
    Http_Print(sock, indexMain3);
}

void Http_LegacyPage(uint8_t sock)
{
    HttpLegacySnapshot *snapshot = &s_legacy[sock];
    AppState_CopySettings(&snapshot->config);
    AppState_ReadStatus(&snapshot->status);
    Network_GetLocalIp(snapshot->ip);
    snapshot->rebootFailed = Persistence_RebootFailed();
    snapshot->saveFailed = Persistence_SaveFailed();
    snapshot->history = Http_PinHistory(sock);
    Http_Stream(sock, Http_RenderLegacy);
}