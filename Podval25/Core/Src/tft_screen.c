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

/** Рисует экран самотеста, состояние устройства и графики. */

#include <string.h>
#include "app_diag.h"
#include "tft_screen.h"
#include "str_utils.h"
#include "../Lib/DriversLCD/stm32_adafruit_lcd.h"
#include "../Lib/DriversLCD/lcd/ili9341.h"
#include "../Lib/DriversLCD/Fonts/fonts.h"

#define UI_BACKGROUND LCD_COLOR(5, 14, 43)
#define UI_HEADER     LCD_COLOR(21, 31, 200)
#define UI_TITLES     LCD_COLOR(12, 39, 124)
#define UI_FRAME      LCD_COLOR(34, 222, 241)
#define UI_INDOOR     LCD_COLOR(255, 65, 75)
#define UI_OUTDOOR    LCD_COLOR(31, 156, 255)
#define UI_INACTIVE   LCD_COLOR(142, 150, 162)
#define UI_HEAT       LCD_COLOR(255, 159, 36)
#define UI_NTP_ERROR  LCD_COLOR(255, 152, 187)
#define PLOT_YELLOW   LCD_COLOR(24, 21, 3)
#define PLOT_FAN      LCD_COLOR(42, 34, 5)
#define PLOT_GRID     LCD_COLOR(139, 131, 79)

/** Размеры и координаты экрана. */
enum
{
    SCREEN_WIDTH = 320, /**< Ширина экрана, пикс. */ SCREEN_HEIGHT = 240, /**< Высота экрана, пикс. */ HALF_WIDTH = 160, /**< Половина ширины экрана, пикс. */
    HEADER_BOTTOM = 22, /**< Нижняя граница заголовка, пикс. */ NETWORK_BOTTOM = 49, /**< Нижняя граница сетевой области, пикс. */ SENSOR_HEADER_BOTTOM = 64, /**< Нижняя граница заголовка датчиков, пикс. */
    CHART_TOP = 110, /**< Верхняя граница графиков, пикс. */
    CPU_BAR_HEIGHT = 2, CPU_BAR_Y = SCREEN_HEIGHT - CPU_BAR_HEIGHT,
    HEADER_TEXT_Y = 4, /**< Координата текста заголовка, пикс. */ FIRST_VALUE_Y = 68, /**< Координата первого показания, пикс. */ SENSOR_ROW_HEIGHT = 15, /**< Высота строки датчика, пикс. */
    PLOT_X = 20, /**< Левая координата графика, пикс. */ PLOT_WIDTH = 135, /**< Ширина графика, пикс. */ PLOT_TOP = 127, /**< Верхняя координата графика, пикс. */ PLOT_BOTTOM = 218, /**< Нижняя координата графика, пикс. */ PLOT_HEIGHT = PLOT_BOTTOM - PLOT_TOP + 1, /**< Высота графика, пикс. */
    NETWORK_DIVIDER_X = 126, /**< Координата сетевого разделителя, пикс. */ IP_X = 128, /**< Координата IP-адреса, пикс. */ VERSION_X = 271, /**< Координата версии, пикс. */
    FAN_X = 201, /**< Координата значка вентилятора, пикс. */ HEAT_X = 225, /**< Координата значка нагревателя, пикс. */ LINK_X = 249, /**< Координата значка связи, пикс. */ ICON_Y = 2, /**< Координата значков, пикс. */
};

static AppStatus s_previous; /**< Последний отображённый снимок состояния. */
static uint8_t s_ip[4]; /**< Последний отображённый IPv4-адрес. */
static uint32_t s_historyRevision; /**< Версия истории на экране. */
static bool s_frameDrawn; /**< Признак отрисованной рамки экрана. */
static uint16_t s_cpuBarWidth;
static bool s_blank; /**< Признак погашенного экрана. */
static bool s_startupDrawn; /**< Признак отрисованного экрана самотеста. */
static bool s_rotated; /**< Текущий поворот дисплея. */
static AppSelfTestStatus s_startupRows[APP_SELFTEST_COUNT]; /**< Последние отображённые состояния этапов самотеста. */
static unsigned s_startupCompleted; /**< Число отображённых завершённых проверок. */
static char s_startupLog[60]; /**< Строка состояния самотеста для экрана. */

static const uint8_t s_ventLogo[] = {
    0x00, 0x00, 0x00, 0x01, 0xf0, 0x00, 0x01, 0xf8, 0x00, 0x03, 0xf8, 0x00, 0x03, 0xf0, 0x00, 0x01,
    0xe0, 0x00, 0x71, 0xc0, 0x00, 0xf9, 0x2f, 0x80, 0xfe, 0x1f, 0x80, 0xfe, 0xdf, 0xc0, 0x7e, 0x0f,
    0xc0, 0x38, 0xc7, 0x80, 0x00, 0xe3, 0x00, 0x01, 0xe0, 0x00, 0x07, 0xf0, 0x00, 0x07, 0xe0, 0x00,
    0x03, 0xe0, 0x00, 0x01, 0x80, 0x00
}; /**< Битовая карта значка вентилятора. */
static const uint8_t s_heatLogo[] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x80, 0x00, 0x01, 0xc0, 0x00, 0x01, 0xe0, 0x00, 0x11,
    0xf0, 0x00, 0x1b, 0xf6, 0x00, 0x1f, 0xf6, 0x00, 0x1f, 0xfe, 0x00, 0x1f, 0xbf, 0x00, 0x3f, 0xbf,
    0x00, 0x3f, 0x9f, 0x00, 0x37, 0x19, 0x00, 0x36, 0x03, 0x00, 0x30, 0x03, 0x00, 0x18, 0x06, 0x00,
    0x08, 0x04, 0x00, 0x00, 0x00, 0x00
}; /**< Битовая карта значка нагревателя. */

/**
 * @brief Заполняет прямоугольник экрана цветом.
 * @param x Координата на экране, пиксели.
 * @param y Координата на экране, пиксели.
 * @param w Ширина прямоугольника, пиксели.
 * @param h Высота области, пиксели.
 * @param color Цвет в формате RGB565.
 */
static void Fill(uint16_t x, uint16_t y, uint16_t w, uint16_t h, uint16_t color)
{
    BSP_LCD_SetTextColor(color);
    BSP_LCD_FillRect(x, y, w, h);
}

/**
 * @brief Рисует текст в заданной позиции.
 * @param x Координата на экране, пиксели.
 * @param y Координата на экране, пиксели.
 * @param text Строка для обработки или передачи.
 * @param font Шрифт дисплея.
 * @param color Цвет в формате RGB565.
 * @param background Цвет фона.
 */
static void Text(uint16_t x, uint16_t y, const char *text, sFONT *font,
                 uint16_t color, uint16_t background)
{
    BSP_LCD_SetFont(font);
    BSP_LCD_SetTextColor(color);
    BSP_LCD_SetBackColor(background);
    if (font == &Font12rus || font == &Font16rus) { text = utf8rus((char *)text); }
    BSP_LCD_DisplayStringAt(x, y, (uint8_t *)text, LEFT_MODE);
}

/**
 * @brief Рисует значок по битовой карте.
 * @param x Координата на экране, пиксели.
 * @param bitmap Битовая карта значка.
 * @param color Цвет в формате RGB565.
 */
static void DrawBitmap(uint16_t x, const uint8_t *bitmap, uint16_t color)
{
    for (unsigned row = 0; row < 18; ++row)
    {
        for (unsigned col = 0; col < 18; ++col)
        {
            if (bitmap[row * 3 + col / 8] & (0x80U >> (col % 8)))
            {
                BSP_LCD_DrawPixel(x + col, ICON_Y + row, color);
            }
        }
    }
}

/**
 * @brief Рисует значок состояния связи.
 * @param color Цвет в формате RGB565.
 */
static void DrawMonitor(uint16_t color)
{
    const uint16_t x = LINK_X;
    const uint16_t y = ICON_Y + 2;
    BSP_LCD_SetTextColor(color);
    BSP_LCD_DrawHLine(x, y, 18);
    BSP_LCD_DrawHLine(x, y + 11, 18);
    BSP_LCD_DrawVLine(x, y, 12);
    BSP_LCD_DrawVLine(x + 17, y, 12);
    BSP_LCD_DrawVLine(x + 8, y + 12, 3);
    BSP_LCD_DrawHLine(x + 4, y + 15, 10);
}

/**
 * @brief Рисует подпись легенды графика.
 * @param x Координата на экране, пиксели.
 * @param y Координата на экране, пиксели.
 * @param label Подпись отображаемого элемента.
 */
static void SmallLegend(uint16_t x, uint16_t y, const char *label)
{
    const unsigned char *text = (const unsigned char *)utf8rus((char *)label);
    for (; *text; ++text, x += 7)
    {
        const uint8_t *glyph = Font12rus.table + (*text - 32U) * Font12rus.Height;
        for (unsigned row = 0; row < 9; ++row)
            for (unsigned column = 0; column < 6; ++column)
                if (glyph[(row * 13 + 6) / 9] & (0x80U >> ((column * 8 + 4) / 6)))
                    BSP_LCD_DrawPixel(x + column, y + row, LCD_COLOR_WHITE);
    }
}

/**
 * @brief Рисует подписи оси графика.
 * @param x Координата на экране, пиксели.
 * @param title Подпись отображаемого элемента.
 * @param top Подписи нижней, средней и верхней отметок.
 * @param middle Подписи нижней, средней и верхней отметок.
 * @param bottom Подписи нижней, средней и верхней отметок.
 */
static void DrawChartLabels(uint16_t x, const char *title, const char *top,
                            const char *middle, const char *bottom)
{
    Text(x + 5, CHART_TOP + 2, title, &Font12rus, LCD_COLOR_WHITE, UI_BACKGROUND);
    Fill(x + 27, 231, 7, 2, UI_INDOOR);
    SmallLegend(x + 37, 226, "Подвал");
    Fill(x + 91, 231, 7, 2, UI_OUTDOOR);
    SmallLegend(x + 101, 226, "Улица");
    Text(x + 3, PLOT_TOP, top, &Font8, LCD_COLOR_WHITE, UI_BACKGROUND);
    Text(x + 3, PLOT_TOP + (PLOT_HEIGHT - 8) / 2, middle, &Font8, LCD_COLOR_WHITE, UI_BACKGROUND);
    Text(x + 3, PLOT_BOTTOM - 7, bottom, &Font8, LCD_COLOR_WHITE, UI_BACKGROUND);
    BSP_LCD_SetTextColor(UI_FRAME);
    BSP_LCD_DrawVLine(x + PLOT_X - 1, PLOT_TOP, PLOT_HEIGHT + 1);
    BSP_LCD_DrawHLine(x + PLOT_X - 1, PLOT_BOTTOM + 1, PLOT_WIDTH + 1);
#ifdef APP_DEMO
    Text(x + 20, 220, "8m", &Font8, LCD_COLOR_WHITE, UI_BACKGROUND);
    Text(x + 82, 220, "4m", &Font8, LCD_COLOR_WHITE, UI_BACKGROUND);
    Text(x + 145, 220, "0m", &Font8, LCD_COLOR_WHITE, UI_BACKGROUND);
#else
    Text(x + 20, 220, "10h", &Font8, LCD_COLOR_WHITE, UI_BACKGROUND);
    Text(x + 82, 220, "5h", &Font8, LCD_COLOR_WHITE, UI_BACKGROUND);
    Text(x + 145, 220, "0h", &Font8, LCD_COLOR_WHITE, UI_BACKGROUND);
#endif
}

/**
 * @brief Рисует статическую рамку основного экрана.
 * @param mac MAC-адрес интерфейса.
 */
static void DrawFrame(const uint8_t mac[6])
{
    BSP_LCD_Clear(UI_BACKGROUND);
    s_cpuBarWidth = 0;
    Fill(1, 1, SCREEN_WIDTH - 2, HEADER_BOTTOM - 1, UI_HEADER);
    Fill(1, NETWORK_BOTTOM + 1, SCREEN_WIDTH - 2, SENSOR_HEADER_BOTTOM - NETWORK_BOTTOM - 1, UI_TITLES);

    const uint16_t horizontal[] = {0, HEADER_BOTTOM, NETWORK_BOTTOM, SENSOR_HEADER_BOTTOM,
                                   CHART_TOP, CPU_BAR_Y - 1};
    BSP_LCD_SetTextColor(UI_FRAME);
    for (unsigned i = 0; i < sizeof(horizontal) / sizeof(horizontal[0]); ++i)
    {
        BSP_LCD_DrawHLine(0, horizontal[i], SCREEN_WIDTH);
    }
    BSP_LCD_DrawVLine(0, 0, CPU_BAR_Y);
    BSP_LCD_DrawVLine(SCREEN_WIDTH - 1, 0, CPU_BAR_Y);
    BSP_LCD_DrawVLine(NETWORK_DIVIDER_X, HEADER_BOTTOM, NETWORK_BOTTOM - HEADER_BOTTOM);
    BSP_LCD_DrawVLine(HALF_WIDTH, NETWORK_BOTTOM, CPU_BAR_Y - NETWORK_BOTTOM);
    BSP_LCD_DrawVLine(198, 4, 14);

    Text(4, HEADER_TEXT_Y, "Ток (мА)", &Font12rus, LCD_COLOR_WHITE, UI_HEADER);
    Text(55, 50, "Подвал", &Font12rus, LCD_COLOR_WHITE, UI_TITLES);
    Text(217, 50, "Улица", &Font12rus, LCD_COLOR_WHITE, UI_TITLES);
    const char *labels[] = {"Температура", "Отн. влажность", "Абс. влажность"};
    for (unsigned col = 0; col < 2; ++col)
    {
        for (unsigned row = 0; row < 3; ++row)
        {
            Text(col * HALF_WIDTH + 4, FIRST_VALUE_Y + row * SENSOR_ROW_HEIGHT - 2,
                 labels[row], &Font12rus, LCD_COLOR_WHITE, UI_BACKGROUND);
        }
    }
    DrawChartLabels(0, "Температура, \xB0" "C", "25", "0", "-25");
    DrawChartLabels(HALF_WIDTH, "Абс. влажн., г/м3", "20", "10", "0");

    char macText[22] = "MAC ";
    char hex[5];
    for (unsigned i = 0; i < 6; ++i)
    {
        AppUint8ToHex(hex, mac[i]);
        macText[4 + 3 * i] = hex[2];
        macText[5 + 3 * i] = hex[3];
        macText[6 + 3 * i] = i == 5 ? '\0' : ':';
    }
    Text(IP_X, 36, macText, &Font12rus, LCD_COLOR_WHITE, UI_BACKGROUND);
    char version[10] = "Ver ";
    AppItoa(version + 4, APP_VERSION);
    Text(VERSION_X - 2, 23, version, &Font12rus, LCD_COLOR_WHITE, UI_BACKGROUND);
#ifdef APP_DEMO
    Text(299, 39, "DEMO", &Font8, UI_INDOOR, UI_BACKGROUND);
#endif
}

/**
 * @brief Обновляет отображаемый IP-адрес.
 * @param ip IPv4-адрес из четырёх октетов.
 */
static void DrawAddress(const uint8_t ip[4])
{
    char text[20] = "IP ";
    AppIpToString(text + 3, ip);
    uint16_t width = VERSION_X - IP_X;
    sFONT *font = strlen(text) * Font12rus.Width <= width ? &Font12rus : &Font8;
    Fill(IP_X, 23, width, Font12rus.Height, UI_BACKGROUND);
    Text(IP_X, 23, text, font, LCD_COLOR_WHITE, UI_BACKGROUND);
}

/**
 * @brief Обновляет название режима на экране.
 * @param mode Режим работы устройства.
 */
static void DrawMode(uint8_t mode)
{
    Fill(1, HEADER_BOTTOM + 1, NETWORK_DIVIDER_X - 1,
         NETWORK_BOTTOM - HEADER_BOTTOM - 1, UI_BACKGROUND);
    if (mode >= APP_NUM_SETTING) { mode = BLOCK_OFF; }

    const char *name = AppModeNames[mode];
    if (mode == BLOCK_OFF || mode == HOOD_ON)
    {
        Text(5, 29, mode == HOOD_ON ? "Вытяжка" : name, &Font12rus, LCD_COLOR_WHITE, UI_BACKGROUND);
        return;
    }

    const char *thresholds = strchr(name, ' ');
    char title[32];
    size_t length = thresholds != NULL ? (size_t)(thresholds - name) : strlen(name);
    if (length >= sizeof(title)) { length = sizeof(title) - 1; }
    memcpy(title, name, length);
    title[length] = '\0';
    Text(5, 23, title, &Font12rus, LCD_COLOR_WHITE, UI_BACKGROUND);
    if (thresholds != NULL)
    {
        Text(5, 36, thresholds + 1, &Font12rus, LCD_COLOR_WHITE, UI_BACKGROUND);
    }
}

/**
 * @brief Подготавливает показание для отображения.
 * @param index Индекс запрашиваемого элемента.
 * @param value Обрабатываемое значение.
 * @return Значение для экрана.
 */
static int16_t DisplayReading(unsigned index, int16_t value)
{
    int16_t unit = index % 3 == 1 ? 100 : 10;
    int32_t rounded = value;
    rounded += rounded < 0 ? -unit / 2 : unit / 2;
    return (int16_t)(rounded / unit);
}

/**
 * @brief Обновляет поле показания датчика.
 * @param index Индекс запрашиваемого элемента.
 * @param value Обрабатываемое значение.
 */
static void DrawReading(unsigned index, int16_t value)
{
    unsigned kind = index % 3;
    uint16_t right = index >= 3 ? 317 : 157;
    uint16_t width = kind == 0 ? 64 : 40;
    uint16_t y = FIRST_VALUE_Y + kind * SENSOR_ROW_HEIGHT - 2;
    uint16_t color = index >= 3 ? UI_OUTDOOR : UI_INDOOR;
    char text[12];
    int32_t magnitude = value;
    char *whole = text;
    if (magnitude < 0)
    {
        *whole++ = '-';
        magnitude = -magnitude;
    }
    if (kind == 1)
    {
        AppItoa(whole, magnitude);
        strcat(text, "%");
    }
    else
    {
        AppItoa(whole, magnitude / 10);
        char *fraction = text + strlen(text);
        *fraction++ = '.';
        *fraction++ = (char)('0' + magnitude % 10);
        if (kind == 0)
        {
            *fraction++ = (char)0xb0;
            *fraction++ = 'C';
        }
        *fraction = '\0';
    }

    size_t length = strlen(text);
    sFONT *font = length * Font12rus.Width <= width ? &Font12rus : &Font8;
    Fill(right - width, y, width, Font12rus.Height, UI_BACKGROUND);
    Text(right - length * font->Width, y, text, font, color, UI_BACKGROUND);
}

/**
 * @brief Обновляет показания часов на экране.
 * @param status Код состояния операции.
 */
static void DrawClock(const AppStatus *status)
{
    char time[] = "--:--";
    if (status->rtcReadable)
    {
        time[0] = (char)('0' + status->hour / 10);
        time[1] = (char)('0' + status->hour % 10);
        time[2] = APP_GETBIT(status->flags, NET_BIT) ? ':' : ' ';
        time[3] = (char)('0' + status->minute / 10);
        time[4] = (char)('0' + status->minute % 10);
    }
    Text(278, HEADER_TEXT_Y, time, &Font12rus,
         status->clockValid && APP_GETBIT(status->flags, NTP_BIT) ? LCD_COLOR_WHITE : UI_NTP_ERROR, UI_HEADER);
}

/**
 * @brief Преобразует значение в вертикальную координату графика.
 * @param value Обрабатываемое значение.
 * @param lower Граница диапазона значений.
 * @param upper Граница диапазона значений.
 * @return Координата Y.
 */
static uint16_t PlotY(int value, int lower, int upper)
{
    if (value <= lower) { return PLOT_BOTTOM; }
    if (value >= upper) { return PLOT_TOP; }
    return (uint16_t)(PLOT_BOTTOM - (value - lower) * (PLOT_HEIGHT - 1) / (upper - lower));
}

/**
 * @brief Рисует отрезок линии графика.
 * @param x Координата на экране, пиксели.
 * @param previous Предыдущее значение или координата.
 * @param now Монотонная метка времени, мс.
 * @param color Цвет в формате RGB565.
 */
static void DrawTrace(uint16_t x, uint16_t previous, uint16_t now, uint16_t color)
{
    BSP_LCD_SetTextColor(color);
    uint16_t top = previous < now ? previous : now;
    uint16_t bottom = previous > now ? previous : now;
    BSP_LCD_DrawVLine(x, top, bottom - top + 1);
}

/**
 * @brief Обновляет графики по версии истории.
 * @param revision Версия данных для согласованного чтения или сохранения.
 * @return true, если графики обновлены.
 */
static bool DrawCharts(uint32_t revision)
{
    uint16_t previous[4] = {0};
    uint8_t previousValid = 0;
    for (unsigned i = 0; i < PLOT_WIDTH; ++i)
    {
        /* Каждый столбец охватывает интервал истории. Сохраняем экстремумы и работу реле. */
        unsigned start = (i * APP_CHART_POINT + PLOT_WIDTH - 1U) / PLOT_WIDTH;
        unsigned end = ((i + 1U) * APP_CHART_POINT + PLOT_WIDTH - 1U) / PLOT_WIDTH;
        bool recorded = false, fanRan = false;
        uint8_t anyValid = 0, allValid = APP_HISTORY_IN_VALID | APP_HISTORY_OUT_VALID;
        uint16_t low[4] = {UINT16_MAX, UINT16_MAX, UINT16_MAX, UINT16_MAX};
        uint16_t high[4] = {0}, current[4] = {0};
        for (unsigned index = start; index < end; ++index) {
            AppHistoryPoint point;
            if (!AppHistory_Read(revision, index, &point)) return false;
            uint8_t valid = (point.validity & APP_HISTORY_RECORDED) ? point.validity : 0U;
            recorded |= valid != 0;
            fanRan |= valid && point.fanRan;
            anyValid |= valid;
            allValid &= valid;
            uint16_t values[] = {
                PlotY(point.tempIn, -2500, 2500), PlotY(point.tempOut, -2500, 2500),
                PlotY(point.absIn, 0, 2000), PlotY(point.absOut, 0, 2000),
            };
            for (unsigned trace = 0; trace < 4; ++trace) {
                if (!(valid & (trace % 2 == 0 ? APP_HISTORY_IN_VALID : APP_HISTORY_OUT_VALID))) continue;
                current[trace] = values[trace];
                if (values[trace] < low[trace]) low[trace] = values[trace];
                if (values[trace] > high[trace]) high[trace] = values[trace];
            }
        }
        uint16_t x = PLOT_X + i;
        uint16_t shade = !recorded ? UI_BACKGROUND : (fanRan ? PLOT_FAN : PLOT_YELLOW);
        BSP_LCD_SetTextColor(i % 15 == 0 ? PLOT_GRID : shade);
        BSP_LCD_DrawVLine(x, PLOT_TOP, PLOT_HEIGHT);
        BSP_LCD_DrawVLine(x + HALF_WIDTH, PLOT_TOP, PLOT_HEIGHT);
        for (unsigned level = 0; level <= 4; ++level)
        {
            uint16_t y = PLOT_TOP + level * (PLOT_HEIGHT - 1) / 4;
            BSP_LCD_DrawPixel(x, y, PLOT_GRID);
            BSP_LCD_DrawPixel(x + HALF_WIDTH, y, PLOT_GRID);
        }

        for (unsigned trace = 0; trace < 4; ++trace)
        {
            uint8_t valid = trace % 2 == 0 ? APP_HISTORY_IN_VALID : APP_HISTORY_OUT_VALID;
            if (!(anyValid & valid)) continue;
            uint16_t traceX = x + (trace >= 2 ? HALF_WIDTH : 0);
            uint16_t color = trace % 2 == 0 ? UI_INDOOR : UI_OUTDOOR;
            if (previousValid & allValid & valid) {
                if (previous[trace] < low[trace]) low[trace] = previous[trace];
                if (previous[trace] > high[trace]) high[trace] = previous[trace];
            }
            DrawTrace(traceX, low[trace], high[trace], color);
            previous[trace] = current[trace];
        }
        previousValid = allValid;
    }
    return true;
}

/**
 * @brief Инициализирует дисплей и сбрасывает кэш отрисовки.
 */
void TftScreen_Init(void)
{
    AppStatus status;
    AppState_ReadStatus(&status);
    s_rotated = APP_GETBIT(status.configFlags, fTFT_180);
    ili9341_SetRotation180(s_rotated);
    BSP_LCD_Init();
    s_frameDrawn = false;
    s_startupDrawn = false;
    s_blank = false;
}

/**
 * @brief Рисует ход самотестирования на экране.
 * @param hasErrors Выход для признака обнаруженной ошибки.
 * @return true после завершения проверок.
 */
bool TftScreen_UpdateStartup(bool *hasErrors)
{
    static const char *const labels[APP_SELFTEST_COUNT] = {
        [APP_SELFTEST_MCU] = "Микроконтроллер",
        [APP_SELFTEST_STORAGE] = "Настройки и Flash",
        [APP_SELFTEST_SENSORS] = "Датчики темп. и влажн.",
        [APP_SELFTEST_CURRENT] = "Датчик тока",
        [APP_SELFTEST_ETHERNET] = "Ethernet W5500 / линк",
        [APP_SELFTEST_IP] = "Сеть / IP",
        [APP_SELFTEST_CLOCK] = "Часы RTC",
        [APP_SELFTEST_NTP] = "Синхронизация NTP",
        [APP_SELFTEST_TASKS] = "Задачи управления",
    };
    static const char *const statuses[] = {
        "ожидание", "проверка", "OK", "ошибка", "пропуск", "нет линка",
    };
    const uint16_t yellow = LCD_COLOR(255, 210, 26);
    const uint16_t track = LCD_COLOR(28, 42, 72);
    const uint16_t colors[] = {
        UI_INACTIVE, yellow, LCD_COLOR(86, 227, 161), UI_INDOOR, UI_INACTIVE, yellow,
    };
/** Координаты экрана самотеста. */
    enum { ROW_Y = 34, ROW_STEP = 18, STATUS_X = 220, RIGHT = 308, BAR_Y = 195, BAR_WIDTH = 296 };
    AppSelfTestSnapshot snapshot;
    AppSelfTest_Read(&snapshot);
    bool first = !s_startupDrawn;
    if (first)
    {
        char version[16] = "v";
        AppItoa(version + 1, APP_VERSION);
        BSP_LCD_Clear(UI_BACKGROUND);
        Fill(0, 0, SCREEN_WIDTH, 30, UI_HEADER);
        Text(10, 7, "ЗАПУСК СИСТЕМЫ", &Font16rus, LCD_COLOR_WHITE, UI_HEADER);
        Text(RIGHT - strlen(version) * Font16rus.Width, 7, version,
             &Font16rus, yellow, UI_HEADER);
        Fill(12, 214, BAR_WIDTH, 1, LCD_COLOR(35, 57, 91));
    }

    unsigned completed = 0;
    unsigned errors = 0;
    unsigned skipped = 0;
    for (unsigned i = 0; i < APP_SELFTEST_COUNT; ++i)
    {
        AppSelfTestStatus status = snapshot.stages[i].status;
        uint16_t y = ROW_Y + i * ROW_STEP;
        if (first) { Text(14, y, labels[i], &Font12rus, LCD_COLOR_WHITE, UI_BACKGROUND); }
        if (first || s_startupRows[i] != status)
        {
            const char *statusText = statuses[status];
            AppDiagCode code = snapshot.stages[i].code;
            if (i == APP_SELFTEST_CLOCK)
            {
                if (code == APP_DIAG_RTC_UNSET) { statusText = "не задано"; }
                if (code == APP_DIAG_RTC_STOPPED) { statusText = "стоп"; }
            }
            if (i == APP_SELFTEST_NTP && status == APP_SELFTEST_WARNING)
            {
                if (code == APP_DIAG_NTP_TIMEOUT) { statusText = "таймаут"; }
                else if (code != APP_DIAG_LINK_DOWN) { statusText = "ошибка"; }
            }
            if (i == APP_SELFTEST_SENSORS && status == APP_SELFTEST_ERROR)
            {
                switch (code)
                {
                    case APP_DIAG_SELFTEST_DHT_IN: statusText = "подвал"; break;
                    case APP_DIAG_SELFTEST_DHT_OUT: statusText = "улица"; break;
                    case APP_DIAG_SELFTEST_DHT_BOTH: statusText = "оба"; break;
                    default: break;
                }
            }
            size_t length = strlen(utf8rus((char *)statusText));
            Fill(STATUS_X, y, RIGHT - STATUS_X, Font12rus.Height, UI_BACKGROUND);
            Text(RIGHT - length * Font12rus.Width, y, statusText,
                 &Font12rus, colors[status], UI_BACKGROUND);
            s_startupRows[i] = status;
        }
        if (status >= APP_SELFTEST_OK) { ++completed; }
        errors += status == APP_SELFTEST_ERROR;
        skipped += status == APP_SELFTEST_SKIPPED;
    }
    bool finished = completed == APP_SELFTEST_COUNT;
    if (first || s_startupCompleted != completed)
    {
        Fill(12, BAR_Y, BAR_WIDTH, 10, finished ? UI_BACKGROUND : track);
        if (!finished && completed)
        {
            Fill(12, BAR_Y, BAR_WIDTH * completed / APP_SELFTEST_COUNT, 10, yellow);
        }
        s_startupCompleted = completed;
    }
    AppDiagRecord logRecord = {0};
    bool hasLog = finished || AppDiag_ReadLatest(&logRecord);
    if (finished)
    {
        logRecord.event = APP_DIAG_EVENT_SELFTEST_END;
        logRecord.parameter = ((uint32_t)errors << 8) | skipped;
    }
    static char logLine[64];
    size_t length = hasLog ? AppDiag_Format(&logRecord, logLine, sizeof(logLine)) : 0;
    if (length && logLine[length - 1] == '\n') { --length; }
    if (length >= sizeof(s_startupLog)) { length = sizeof(s_startupLog) - 1U; }
    logLine[length] = '\0';
    if (first || strcmp(s_startupLog, logLine) != 0)
    {
        Fill(12, 221, BAR_WIDTH, Font12rus.Height, UI_BACKGROUND);
        sFONT *font = length * Font12rus.Width <= BAR_WIDTH ? &Font12rus : &Font8;
        if (length)
        {
            Text(12, 221 + (Font12rus.Height - font->Height) / 2, logLine, font,
                 LCD_COLOR_WHITE, UI_BACKGROUND);
        }
        strcpy(s_startupLog, logLine);
    }
    *hasErrors = errors != 0;
    s_startupDrawn = true;
    s_frameDrawn = false;
    return finished;
}

/**
 * @brief Обновляет изменившиеся поля основного экрана.
 * @param status Снимок состояния для отображения.
 * @param ip IPv4-адрес из четырёх октетов.
 * @param mac MAC-адрес интерфейса.
 * @return true при обновлении экрана.
 */
bool TftScreen_Update(const AppStatus *status, const uint8_t ip[4], const uint8_t mac[6])
{
    s_startupDrawn = false;
    bool rotated = APP_GETBIT(status->configFlags, fTFT_180);
    if (rotated != s_rotated)
    {
        s_rotated = rotated;
        ili9341_SetRotation180(rotated);
        s_frameDrawn = false;
    }
    if (APP_GETBIT(status->configFlags, fTFT_OFF))
    {
        if (!s_blank) { BSP_LCD_Clear(LCD_COLOR_BLACK); }
        s_blank = true;
        s_frameDrawn = false;
        return false;
    }

    bool first = !s_frameDrawn;
    if (first) { DrawFrame(mac); }
    s_blank = false;

    if (first || memcmp(ip, s_ip, sizeof(s_ip)) != 0)
    {
        DrawAddress(ip);
        memcpy(s_ip, ip, sizeof(s_ip));
    }
    if (first || status->mode != s_previous.mode) { DrawMode(status->mode); }

    uint8_t changed = status->flags ^ s_previous.flags;
    if (first || status->current != s_previous.current || status->currentValid != s_previous.currentValid ||
        APP_GETBIT(changed, TEST_BIT))
    {
        char current[6];
        AppItoa(current, status->current);
        Fill(69, HEADER_TEXT_Y, 33, Font12rus.Height, UI_HEADER);
        Text(69, HEADER_TEXT_Y, status->currentValid ? current : "--",
             !status->currentValid || status->current < 10000U ? &Font12rus : &Font8,
             APP_GETBIT(status->flags, TEST_BIT) ? LCD_COLOR_WHITE : UI_INDOOR, UI_HEADER);
    }
    if (first || status->inErr != s_previous.inErr || status->outErr != s_previous.outErr)
    {
        uint16_t error = (uint16_t)((status->inErr << 8) | status->outErr);
        char code[7];
        Fill(102, HEADER_TEXT_Y, 96, Font12rus.Height, UI_HEADER);
        Text(102, HEADER_TEXT_Y, error ? "Датчики" : "Датчики OK",
             &Font12rus, LCD_COLOR_YELLOW, UI_HEADER);
        if (error)
        {
            Text(164, HEADER_TEXT_Y, AppUint16ToHex(code, error) + 2,
                 &Font12rus, LCD_COLOR_YELLOW, UI_HEADER);
        }
    }
    if (first || status->rtcReadable != s_previous.rtcReadable ||
        status->clockValid != s_previous.clockValid ||
        status->hour != s_previous.hour || status->minute != s_previous.minute ||
        APP_GETBIT(changed, NTP_BIT) || (status->rtcReadable && APP_GETBIT(changed, NET_BIT)))
    {
        DrawClock(status);
    }
    if (first || APP_GETBIT(changed, FAN_BIT) || APP_GETBIT(changed, TEST_BIT))
    {
        uint16_t active = APP_GETBIT(status->flags, TEST_BIT) ? LCD_COLOR_CYAN : UI_INDOOR;
        DrawBitmap(FAN_X, s_ventLogo, APP_GETBIT(status->flags, FAN_BIT) ? active : UI_INACTIVE);
    }
    if (first || APP_GETBIT(changed, HEAT_BIT))
    {
        DrawBitmap(HEAT_X, s_heatLogo, APP_GETBIT(status->flags, HEAT_BIT) ? UI_HEAT : UI_INACTIVE);
    }
    if (first || status->linkUp != s_previous.linkUp)
    {
        DrawMonitor(status->linkUp ? LCD_COLOR_GREEN : UI_INACTIVE);
    }

    const int16_t readings[] = {
        status->tempIn, status->relIn, status->absIn, status->tempOut, status->relOut, status->absOut,
    };
    const int16_t previous[] = {
        s_previous.tempIn, s_previous.relIn, s_previous.absIn,
        s_previous.tempOut, s_previous.relOut, s_previous.absOut,
    };
    for (unsigned i = 0; i < sizeof(readings) / sizeof(readings[0]); ++i)
    {
        int16_t displayed = DisplayReading(i, readings[i]);
        if (first || displayed != DisplayReading(i, previous[i])) { DrawReading(i, displayed); }
    }
    s_previous = *status;
    s_frameDrawn = true;

    uint32_t revision = AppHistory_Revision();
    if (first || revision != s_historyRevision)
    {
        if (!DrawCharts(revision)) { return false; }
        s_historyRevision = revision;
        return !first;
    }
    return false;
}

void TftScreen_UpdateCpuLoad(uint32_t totalCycles, uint32_t idleCycles)
{
    if (!s_frameDrawn || totalCycles == 0) { return; }
    uint32_t busyCycles = idleCycles < totalCycles ? totalCycles - idleCycles : 0;
    uint16_t width = (uint16_t)(((uint64_t)busyCycles * SCREEN_WIDTH + totalCycles / 2U) /
                                totalCycles);
    if (width > s_cpuBarWidth)
    {
        Fill(s_cpuBarWidth, CPU_BAR_Y, width - s_cpuBarWidth, CPU_BAR_HEIGHT, LCD_COLOR_RED);
    }
    else if (width < s_cpuBarWidth)
    {
        Fill(width, CPU_BAR_Y, s_cpuBarWidth - width, CPU_BAR_HEIGHT, UI_BACKGROUND);
    }
    s_cpuBarWidth = width;
}
