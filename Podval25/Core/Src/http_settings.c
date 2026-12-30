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

/** Разбирает и проверяет параметры формы настроек. */

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include "http_internal.h"
#include "control.h"
#include "persistence.h"
#include "str_utils.h"

/**
 * @brief Разбирает IPv4-адрес из строки.
 * @param value Обрабатываемое значение.
 * @param ip IPv4-адрес из четырёх октетов.
 * @param strict Признак строгой проверки формата.
 * @return true при корректном адресе.
 */
static bool Http_ParseIp(const char *value, uint8_t ip[4], bool strict)
{
    char canonical[16];
    return AppParseIpAddress(value, '.', ip) &&
           (!strict || !strcmp(value, AppIpToString(canonical, ip)));
}

/**
 * @brief Проверяет адрес или имя NTP-сервера.
 * @param value Обрабатываемое значение.
 * @return true при допустимом имени.
 */
static bool Http_ValidNtpServer(const char *value)
{
    uint8_t ip[4];
    char canonical[16];
    size_t length = strlen(value);
    if (length == 0U || length > 63U) return false;
    if (AppParseIpAddress(value, '.', ip))
        return !strcmp(value, AppIpToString(canonical, ip));

    size_t labelLength = 0;
    bool labelStart = true;
    for (size_t i = 0; i <= length; ++i)
    {
        char ch = value[i];
        if (ch == '.' || ch == '\0')
        {
            if (labelLength == 0U || value[i - 1U] == '-') return false;
            labelLength = 0;
            labelStart = true;
            continue;
        }
        bool alphaNumeric = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                            (ch >= '0' && ch <= '9');
        if (!alphaNumeric && ch != '-') return false;
        if (labelStart && ch == '-') return false;
        labelStart = false;
        if (++labelLength > 63U) return false;
    }
    return true;
}

/**
 * @brief Проверяет строковое значение поправки.
 * @param value Обрабатываемое значение.
 * @return true при допустимом значении.
 */
static bool Http_ValidCorrection(const char *value)
{
    if (*value == '-') ++value;
    size_t digits = strspn(value, "0123456789");
    return digits > 0 && digits <= 3 && value[digits] == '\0';
}

/**
 * @brief Разбирает и проверяет параметры формы.
 * @param buf Буфер данных для чтения или записи.
 * @param strict Признак строгой проверки формата.
 * @return Имя ошибочного поля или NULL.
 */
const char *Http_ParseSettings(char *buf, bool strict)
{
    static const struct { const char *name; /**< Имя устройства или сервера. */ uint8_t bit; /**< Номер бита настройки. */ } checkboxes[] = {
        {"TFT_OFF", fTFT_OFF}, {"TFT_180", fTFT_180}, {"TFT_RST", fTFT_RST},
        {"DHCP", fDHCP}, {"NTP", fNTP}, {"UPDATE", fUPDATE}, {"BEEP", fBEEP},
        {"TEST", fTEST}, {"AUTO", fAUTO}, {"QUICK", fFULL_WEB},
    };
    ControlCommand command = {0};
    bool settingsForm = false;
    const char *invalid = "HTTP/1.1 400 Bad Request\r\nConnection: close\r\n\r\nInvalid settings.\r\n";
    if (!strict) {
        char *end = strstr(buf, " HTTP");
        if (end != NULL) *end = '\0';
    }

    char *field;
    while ((field = strtok_r(buf, "&", &buf)) != NULL)
    {
        char *value = strchr(field, '=');
        if (value == NULL) {
            if (strict) return invalid;
            continue;
        }
        *value++ = '\0';

        if (strcmp(field, "send") == 0)
        {
            settingsForm = strict ? !strcmp(value, "Apply") : strcmp(value, "%3E%3E") != 0;
        }
        else if (strcmp(field, "RST") == 0)
        {
            if (strict) return invalid;
            command.reset = strcmp(value, "on") == 0;
        }
        else if (strcmp(field, "mode") == 0)
        {
            unsigned mode = (unsigned)(value[0] - '0');
            if (mode < APP_NUM_SETTING && value[1] == '\0')
            {
                command.mode = (uint8_t)mode;
                command.fields |= CONTROL_SET_MODE;
            }
            else if (strict) return invalid;
        }
        else if (strcmp(field, "IP") == 0)
        {
            if (Http_ParseIp(value, command.ip, strict)) { command.fields |= CONTROL_SET_IP; }
            else if (strict) return invalid;
        }
        else if (strcmp(field, "DNS") == 0)
        {
            if (Http_ParseIp(value, command.dns, strict)) { command.fields |= CONTROL_SET_DNS; }
            else if (strict) return invalid;
        }
        else if (strcmp(field, "gateway") == 0)
        {
            if (Http_ParseIp(value, command.gateway, strict)) { command.fields |= CONTROL_SET_GATEWAY; }
            else if (strict) return invalid;
        }
        else if (strcmp(field, "mask") == 0)
        {
            if (Http_ParseIp(value, command.mask, strict)) { command.fields |= CONTROL_SET_MASK; }
            else if (strict) return invalid;
        }
        else if (strcmp(field, "ntpServer") == 0)
        {
            if (Http_ValidNtpServer(value))
            {
                memset(command.ntpServer, 0, sizeof(command.ntpServer));
                strncpy(command.ntpServer, value, sizeof(command.ntpServer) - 1U);
                command.fields |= CONTROL_SET_NTP_SERVER;
            }
            else if (strict) return invalid;
        }
        else if (strcmp(field, "timezone") == 0)
        {
            char *end;
            long minutes = strtol(value, &end, 10);
            if (!*value || *end || minutes < -720 || minutes > 840) return invalid;
            command.timezoneMinutes = (int16_t)minutes;
            command.fields |= CONTROL_SET_TIMEZONE;
        }
        else if (strcmp(field, "CONST") == 0)
        {
            if (strict && (strspn(value, "0123456789") != strlen(value) ||
                           !*value || strlen(value) > 4U || atol(value) > 6553)) return invalid;
            command.offset = (uint16_t)atol(value);
            command.fields |= CONTROL_SET_OFFSET;
        }
        else if (strcmp(field, "CurMin") == 0)
        {
            if (strict && (strspn(value, "0123456789") != strlen(value) ||
                           !*value || strlen(value) > 4U)) return invalid;
            command.minCurrent = (uint16_t)atol(value);
            command.fields |= CONTROL_SET_MIN_CURRENT;
        }
        else if (strcmp(field, "eTIN") == 0)
        {
            if (strict && !Http_ValidCorrection(value)) return invalid;
            command.tempIn = (int16_t)atol(value);
            command.fields |= CONTROL_SET_TEMP_IN;
        }
        else if (strcmp(field, "eTOUT") == 0)
        {
            if (strict && !Http_ValidCorrection(value)) return invalid;
            command.tempOut = (int16_t)atol(value);
            command.fields |= CONTROL_SET_TEMP_OUT;
        }
        else if (strcmp(field, "eHIN") == 0)
        {
            if (strict && !Http_ValidCorrection(value)) return invalid;
            command.humIn = (int16_t)atol(value);
            command.fields |= CONTROL_SET_HUM_IN;
        }
        else if (strcmp(field, "eHOUT") == 0)
        {
            if (strict && !Http_ValidCorrection(value)) return invalid;
            command.humOut = (int16_t)atol(value);
            command.fields |= CONTROL_SET_HUM_OUT;
        }
        else if (strcmp(field, "AVG") == 0)
        {
            if (value[0] >= '1' && value[0] <= '9' && value[1] == '\0')
            {
                command.averageWindow = (uint8_t)(value[0] - '0');
            }
            else if (strcmp(value, "10") == 0)
            {
                command.averageWindow = 10;
            }
            else
            {
                return "HTTP/1.1 400 Bad Request\r\nConnection: close\r\n\r\nAveraging window must be an integer from 1 to 10.\r\n";
            }
            command.fields |= CONTROL_SET_AVERAGE_WINDOW;
        }
        else if (strcmp(value, "on") == 0)
        {
            unsigned i;
            for (i = 0; i < sizeof(checkboxes) / sizeof(checkboxes[0]); ++i)
            {
                if (strcmp(field, checkboxes[i].name) == 0)
                {
                    APP_SETBIT1(command.flags, checkboxes[i].bit);
                    break;
                }
            }
            if (strict && (i == sizeof(checkboxes) / sizeof(checkboxes[0]) ||
                           checkboxes[i].bit == fFULL_WEB)) return invalid;
        }
        else if (strict) return invalid;
    }

    if (strict && (!settingsForm ||
        command.fields != (CONTROL_SET_MODE | CONTROL_SET_IP | CONTROL_SET_DNS |
                           CONTROL_SET_GATEWAY | CONTROL_SET_MASK | CONTROL_SET_OFFSET |
                           CONTROL_SET_MIN_CURRENT | CONTROL_SET_TEMP_IN | CONTROL_SET_TEMP_OUT |
                           CONTROL_SET_HUM_IN | CONTROL_SET_HUM_OUT | CONTROL_SET_AVERAGE_WINDOW |
                           CONTROL_SET_NTP_SERVER | CONTROL_SET_TIMEZONE)))
        return invalid;
    command.flagMask = 1U << fFULL_WEB;
    if (settingsForm)
    {
        command.fields |= CONTROL_SAVE_SETTINGS;
        command.flagMask = 0;
        for (unsigned i = 0; i < sizeof(checkboxes) / sizeof(checkboxes[0]); ++i)
        {
            if (checkboxes[i].bit != fFULL_WEB) { APP_SETBIT1(command.flagMask, checkboxes[i].bit); }
        }
    }
    if (!Control_QueueCommand(&command))
    {
        return "HTTP/1.1 503 Service Unavailable\r\nRetry-After: 2\r\nConnection: close\r\n\r\nSettings queue is busy. Retry the request.\r\n";
    }
    if (command.reset) { Persistence_ClearRebootFailure(); }
    return strict ? "HTTP/1.1 202 Accepted\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n"
                  : "HTTP/1.1 202 Accepted\r\nRefresh: 2; url=/\r\nConnection: close\r\n\r\nSettings queued.\r\n";
}
