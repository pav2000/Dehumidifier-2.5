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

/** Преобразует диагностические записи в читаемый текст. */

#include "app_diag.h"
#include "../Lib/EmbeddedLib/printf.h"

/**
 * @brief Находит название диагностического события.
 * @param event Идентификатор диагностического события.
 * @return Строка названия события.
 */
static const char *EventName(uint16_t event)
{
    static const char *const names[] = {
        [APP_DIAG_EVENT_BOOT] = "BOOT",
        [APP_DIAG_EVENT_RESET] = "RESET",
        [APP_DIAG_EVENT_MCU_INIT] = "MCU INIT",
        [APP_DIAG_EVENT_CONFIG] = "CFG",
        [APP_DIAG_EVENT_FAN_INITIAL] = "FAN INIT",
        [APP_DIAG_EVENT_TFT_INIT_SENT] = "TFT INIT",
        [APP_DIAG_EVENT_RTOS] = "RTOS",
        [APP_DIAG_EVENT_SPI_INIT] = "SPI INIT",
        [APP_DIAG_EVENT_CONTROL_QUEUE] = "CTRL QUEUE",
        [APP_DIAG_EVENT_TASK_CREATED] = "TASK CREATE",
        [APP_DIAG_EVENT_TASK_STARTED] = "TASK START",
        [APP_DIAG_EVENT_ADC_CALIBRATION] = "ADC CAL",
        [APP_DIAG_EVENT_ADC_ZERO] = "ADC ZERO",
        [APP_DIAG_EVENT_RTC_PROGRESS] = "RTC PROGRESS",
        [APP_DIAG_EVENT_DHT_IN] = "DHT IN",
        [APP_DIAG_EVENT_DHT_OUT] = "DHT OUT",
        [APP_DIAG_EVENT_RTC_READ] = "RTC READ",
        [APP_DIAG_EVENT_FLASH_CAPACITY] = "FLASH",
        [APP_DIAG_EVENT_FLASH_JEDEC] = "FLASH JEDEC",
        [APP_DIAG_EVENT_WEB_CHECK] = "WEB",
        [APP_DIAG_EVENT_W5500_PROBE] = "W5500 PROBE",
        [APP_DIAG_EVENT_W5500_INIT] = "W5500 INIT",
        [APP_DIAG_EVENT_NET_MODE] = "NET MODE",
        [APP_DIAG_EVENT_NET_LINK] = "LINK",
        [APP_DIAG_EVENT_NET_DHCP] = "DHCP",
        [APP_DIAG_EVENT_NET_SOURCE] = "NET SRC",
        [APP_DIAG_EVENT_NET_MAC_HIGH] = "NET MAC HIGH",
        [APP_DIAG_EVENT_NET_MAC_LOW] = "NET MAC LOW",
        [APP_DIAG_EVENT_NET_IP] = "NET IP",
        [APP_DIAG_EVENT_NET_MASK] = "NET MASK",
        [APP_DIAG_EVENT_NET_GATEWAY] = "NET GW",
        [APP_DIAG_EVENT_NET_DNS] = "NET DNS",
        [APP_DIAG_EVENT_NET_HTTP_PORT] = "HTTP PORT",
        [APP_DIAG_EVENT_NET_NTP] = "NTP",
        [APP_DIAG_EVENT_HTTP_OPEN] = "HTTP OPEN",
        [APP_DIAG_EVENT_HTTP_LISTEN] = "HTTP LISTEN",
        [APP_DIAG_EVENT_REPEATS] = "REPEATS",
        [APP_DIAG_EVENT_FAN_COMMAND] = "FAN",
        [APP_DIAG_EVENT_SPI_POLL] = "SPI POLL",
        [APP_DIAG_EVENT_SPI_DMA] = "SPI DMA",
        [APP_DIAG_EVENT_SPI_SELECT] = "SPI CS",
        [APP_DIAG_EVENT_CONFIG_SAVE] = "CFG SAVE",
        [APP_DIAG_EVENT_HTTP_TX] = "HTTP TX",
        [APP_DIAG_EVENT_WEB_READ] = "WEB READ",
        [APP_DIAG_EVENT_INSTALL_START] = "INSTALL START",
        [APP_DIAG_EVENT_INSTALL_ERASE] = "INSTALL ERASE",
        [APP_DIAG_EVENT_INSTALL_RESULT] = "INSTALL",
        [APP_DIAG_EVENT_INSTALL_REQUEST] = "INSTALL REQUEST",
        [APP_DIAG_EVENT_NTP_RESULT] = "NTP SYNC",
        [APP_DIAG_EVENT_WEB_METADATA] = "WEB DIR",
        [APP_DIAG_EVENT_SELFTEST_START] = "SELFTEST START",
        [APP_DIAG_EVENT_SELFTEST_STAGE] = "SELFTEST",
        [APP_DIAG_EVENT_SELFTEST_END] = "SELFTEST END",
        [APP_DIAG_EVENT_SCREEN_MAIN] = "SCREEN MAIN",
        [APP_DIAG_EVENT_DNS_RESULT] = "DNS",
        [APP_DIAG_EVENT_HEAP_FREE] = "HEAP FREE",
        [APP_DIAG_EVENT_STACK_MIN_FREE] = "STACK MIN FREE",
        [APP_DIAG_EVENT_STACK_OVERFLOW] = "STACK OVERFLOW"
    };
    return event < sizeof(names) / sizeof(names[0]) && names[event] ? names[event] : "EVENT";
}

/**
 * @brief Находит название задачи по коду.
 * @param task Код задачи.
 * @return Строка названия задачи.
 */
static const char *TaskName(uint32_t task)
{
    switch (task)
    {
        case APP_DIAG_TASK_SENSOR: return "ReadSensor";
        case APP_DIAG_TASK_TFT: return "UpdateTFT";
        case APP_DIAG_TASK_WEB: return "WebTask";
        default: return "?";
    }
}

/**
 * @brief Расшифровывает этап запуска контроллера.
 * @param stage Идентификатор этапа операции.
 * @return Название этапа.
 */
static const char *McuStage(uint32_t stage)
{
    switch (stage)
    {
        case APP_DIAG_MCU_HAL: return "HAL";
        case APP_DIAG_MCU_CLOCK: return "CLOCK";
        case APP_DIAG_MCU_ADC: return "ADC";
        case APP_DIAG_MCU_IWDG: return "IWDG";
        case APP_DIAG_MCU_RTC: return "RTC";
        case APP_DIAG_MCU_UART: return "UART";
        case APP_DIAG_MCU_SPI1: return "SPI1";
        case APP_DIAG_MCU_SPI2: return "SPI2";
        default: return "?";
    }
}

/**
 * @brief Форматирует подписанный IPv4-адрес.
 * @param out Буфер результата.
 * @param capacity Размер буфера в байтах.
 * @param label Подпись отображаемого элемента.
 * @param ip IPv4-адрес из четырёх октетов.
 * @return Результат форматирования.
 */
static int FormatIp(char *out, size_t capacity, const char *label, uint32_t ip)
{
    return snprintf_(out, capacity, "%s %u.%u.%u.%u\n", label,
                    (unsigned)(ip >> 24), (unsigned)((ip >> 16) & 255U),
                    (unsigned)((ip >> 8) & 255U), (unsigned)(ip & 255U));
}

/**
 * @brief Форматирует диагностическую ошибку.
 * @param record Указатель на диагностическую запись.
 * @param label Подпись отображаемого элемента.
 * @param out Буфер результата.
 * @param capacity Размер буфера в байтах.
 * @return Результат форматирования.
 */
static int FormatError(const AppDiagRecord *record, const char *label, char *out, size_t capacity)
{
    uint32_t raw = record->parameter;
    switch (record->event)
    {
        case APP_DIAG_EVENT_ADC_CALIBRATION:
            if (record->code == APP_DIAG_ADC_HW_CALIBRATION)
                return snprintf_(out, capacity, "ADC HW CAL %d HAL=%lu\n",
                                 record->code, (unsigned long)raw);
            return snprintf_(out, capacity, "%s %d raw=0x%lX\n", label,
                             record->code, (unsigned long)raw);
        case APP_DIAG_EVENT_TASK_CREATED:
            return snprintf_(out, capacity, "%s %s %d\n", label, TaskName(raw), record->code);
        case APP_DIAG_EVENT_MCU_INIT:
            return snprintf_(out, capacity, "%s %s %d\n", label, McuStage(raw), record->code);
        case APP_DIAG_EVENT_CONFIG_SAVE:
            return snprintf_(out, capacity, "%s %d step=%lu raw=%lu\n", label, record->code,
                            (unsigned long)(raw >> 8), (unsigned long)(raw & 255U));
        default:
            return snprintf_(out, capacity, "%s %d raw=0x%lX\n", label,
                            record->code, (unsigned long)raw);
    }
}

/**
 * @brief Форматирует успешное диагностическое событие.
 * @param record Указатель на диагностическую запись.
 * @param label Подпись отображаемого элемента.
 * @param out Буфер результата.
 * @param capacity Размер буфера в байтах.
 * @return Результат форматирования.
 */
static int FormatSuccess(const AppDiagRecord *record, const char *label, char *out, size_t capacity)
{
    uint32_t value = record->parameter;
    switch (record->event)
    {
        case APP_DIAG_EVENT_BOOT:
            return snprintf_(out, capacity, "BOOT v%lu\n", (unsigned long)value);
        case APP_DIAG_EVENT_RESET:
            return snprintf_(out, capacity, "RESET%s%s%s%s%s%s%s\n",
                             value & APP_DIAG_RESET_PIN ? " PIN" : "",
                             value & APP_DIAG_RESET_POWER ? " POWER" : "",
                             value & APP_DIAG_RESET_SOFTWARE ? " SOFTWARE" : "",
                             value & APP_DIAG_RESET_IWDG ? " IWDG" : "",
                             value & APP_DIAG_RESET_WWDG ? " WWDG" : "",
                             value & APP_DIAG_RESET_LOW_POWER ? " LOW POWER" : "",
                             value ? "" : " UNKNOWN");
        case APP_DIAG_EVENT_HEAP_FREE:
            return snprintf_(out, capacity, "%s %lu B\n", label, (unsigned long)value);
        case APP_DIAG_EVENT_STACK_MIN_FREE:
            return snprintf_(out, capacity, "%s %s %u B\n", label, TaskName(value >> 16),
                             (unsigned)(value & UINT16_MAX));
        case APP_DIAG_EVENT_FLASH_JEDEC:
        case APP_DIAG_EVENT_NET_MAC_HIGH:
        case APP_DIAG_EVENT_NET_MAC_LOW:
            return snprintf_(out, capacity, "%s 0x%lX\n", label, (unsigned long)value);
        case APP_DIAG_EVENT_CONFIG:
            return snprintf_(out, capacity, "%s\n", value ? "CFG OK" : "CFG DEFAULT");
        case APP_DIAG_EVENT_FAN_INITIAL:
        case APP_DIAG_EVENT_FAN_COMMAND:
            return snprintf_(out, capacity, "%s %s\n", label, value ? "ON" : "OFF");
        case APP_DIAG_EVENT_NET_LINK:
            return snprintf_(out, capacity, "LINK %s\n", value ? "UP" : "DOWN");
        case APP_DIAG_EVENT_NET_MODE:
        case APP_DIAG_EVENT_NET_SOURCE:
            return snprintf_(out, capacity, "%s %s\n", label, value == APP_DIAG_NET_DHCP ? "DHCP" : "STATIC");
        case APP_DIAG_EVENT_WEB_CHECK:
            return snprintf_(out, capacity, "%s\n", value == APP_DIAG_WEB_READY ? "WEB READY" : "WEB EMPTY");
        case APP_DIAG_EVENT_TFT_INIT_SENT:
            return snprintf_(out, capacity, "TFT INIT SENT\n");
        case APP_DIAG_EVENT_TASK_CREATED:
        case APP_DIAG_EVENT_TASK_STARTED:
            return snprintf_(out, capacity, "%s %s OK\n", label, TaskName(value));
        case APP_DIAG_EVENT_FLASH_CAPACITY:
            return snprintf_(out, capacity, "FLASH OK %lu KiB\n", (unsigned long)(value / 1024U));
        case APP_DIAG_EVENT_ADC_CALIBRATION:
            return snprintf_(out, capacity, "ADC CAL OK %lu\n", (unsigned long)value);
        case APP_DIAG_EVENT_W5500_PROBE:
            return snprintf_(out, capacity, "W5500 PROBE OK 0x%lX\n", (unsigned long)value);
        case APP_DIAG_EVENT_NET_IP:
        case APP_DIAG_EVENT_NET_MASK:
        case APP_DIAG_EVENT_NET_GATEWAY:
        case APP_DIAG_EVENT_NET_DNS:
            return FormatIp(out, capacity, label, value);
        case APP_DIAG_EVENT_NET_NTP:
            return value ? snprintf_(out, capacity, "NTP ON len=%lu\n", (unsigned long)value) :
                           snprintf_(out, capacity, "NTP OFF\n");
        case APP_DIAG_EVENT_DNS_RESULT:
            return FormatIp(out, capacity, label, value);
        case APP_DIAG_EVENT_NET_HTTP_PORT:
            return snprintf_(out, capacity, "HTTP PORT %lu\n", (unsigned long)value);
        case APP_DIAG_EVENT_REPEATS:
            return snprintf_(out, capacity, "%s x%u\n", EventName((uint16_t)(value >> 16)),
                            (unsigned)(value & 65535U));
        case APP_DIAG_EVENT_INSTALL_START:
            return snprintf_(out, capacity, "INSTALL START\n");
        case APP_DIAG_EVENT_INSTALL_RESULT:
            return snprintf_(out, capacity, "INSTALL OK files=%lu\n", (unsigned long)value);
        default:
            return snprintf_(out, capacity, "%s OK\n", label);
    }
}

/**
 * @brief Форматирует запись журнала с переводом строки.
 * @param record Указатель на диагностическую запись.
 * @param out Буфер результата.
 * @param capacity Размер буфера в байтах.
 * @return Длина результата в байтах.
 */
size_t AppDiag_Format(const AppDiagRecord *record, char *out, size_t capacity)
{
    const char *label = EventName(record->event);
    int size;
    switch (record->event)
    {
        case APP_DIAG_EVENT_STACK_OVERFLOW:
            size = snprintf_(out, capacity, "%s\n", label);
            break;
        case APP_DIAG_EVENT_SELFTEST_START:
        case APP_DIAG_EVENT_SCREEN_MAIN:
            size = snprintf_(out, capacity, "%s\n", label);
            break;
        case APP_DIAG_EVENT_ADC_ZERO:
        {
            unsigned offset = record->parameter >> 16;
            size = snprintf_(out, capacity, "%s %d offset=%u.%u mV spread=%u ADC\n",
                             label, record->code, offset / 10U, offset % 10U,
                             (unsigned)(record->parameter & 65535U));
            break;
        }
        case APP_DIAG_EVENT_RTC_PROGRESS:
            size = snprintf_(out, capacity, "%s %d interval=%u ms advance=%d s\n",
                             label, record->code, (unsigned)(record->parameter >> 16),
                             (record->parameter & 65535U) == UINT16_MAX
                                 ? -1 : (int)(record->parameter & 65535U));
            break;
        case APP_DIAG_EVENT_SELFTEST_STAGE:
        {
            static const char *const names[APP_SELFTEST_COUNT] = {
                [APP_SELFTEST_MCU] = "MCU",
                [APP_SELFTEST_STORAGE] = "CFG/FLASH",
                [APP_SELFTEST_SENSORS] = "DHT",
                [APP_SELFTEST_CURRENT] = "CURRENT",
                [APP_SELFTEST_ETHERNET] = "W5500/LINK",
                [APP_SELFTEST_IP] = "IP",
                [APP_SELFTEST_CLOCK] = "RTC",
                [APP_SELFTEST_NTP] = "NTP",
                [APP_SELFTEST_TASKS] = "TASKS",
            };
            uint32_t stage = record->parameter >> 8;
            unsigned status = record->parameter & 255U;
            const char *name = stage < APP_SELFTEST_COUNT ? names[stage] : "?";
            if (status == APP_SELFTEST_ERROR)
            {
                const char *sensor = "";
                if (record->code == APP_DIAG_SELFTEST_DHT_IN) { sensor = " IN"; }
                else if (record->code == APP_DIAG_SELFTEST_DHT_OUT) { sensor = " OUT"; }
                else if (record->code == APP_DIAG_SELFTEST_DHT_BOTH) { sensor = " IN+OUT"; }
                size = snprintf_(out, capacity, "%s %s%s ERROR %d\n", label, name, sensor, record->code);
            }
            else if (status == APP_SELFTEST_WARNING && record->code != APP_DIAG_OK)
            {
                size = snprintf_(out, capacity, "%s %s WARN %d\n", label, name, record->code);
            }
            else
            {
                size = snprintf_(out, capacity, "%s %s %s\n", label, name,
                                status == APP_SELFTEST_SKIPPED ? "SKIPPED" :
                                status == APP_SELFTEST_WARNING ? "WARN LINK DOWN" : "OK");
            }
            break;
        }
        case APP_DIAG_EVENT_SELFTEST_END:
            size = snprintf_(out, capacity, "%s errors=%lu skipped=%u\n", label,
                            (unsigned long)(record->parameter >> 8),
                            (unsigned)(record->parameter & 255U));
            break;
        default:
            size = record->code ? FormatError(record, label, out, capacity) :
                                  FormatSuccess(record, label, out, capacity);
            break;
    }
    return size > 0 && (size_t)size < capacity ? (size_t)size : 0;
}
