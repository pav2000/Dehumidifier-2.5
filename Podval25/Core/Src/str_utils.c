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

/** Преобразует числа и IPv4-адреса между строковым и числовым видами. */

#include "str_utils.h"
#include <stdbool.h>
#include <string.h>
#include <stdlib.h>
#include <limits.h>
#include <math.h>

static const char kHexDigits[] = "0123456789ABCDEF"; /**< Цифры для шестнадцатеричного форматирования. */

/**
 * @brief Форматирует целое число в конец буфера.
 * @param tmp Буфер данных для чтения или записи.
 * @param tmpSize Размер временного буфера.
 * @param value Обрабатываемое значение.
 * @return Указатель на начало числа.
 */
static char *itoa_core(char *tmp, int tmpSize, long value)
{
    unsigned long uval;
    bool neg = false;
    int i = tmpSize;

    tmp[--i] = '\0';

    if (value < 0)
    {
        neg = true;
        uval = (unsigned long)(-value);
    }
    else
    {
        uval = (unsigned long)value;
    }

    do
    {
        tmp[--i] = (char)('0' + (uval % 10U));
        uval /= 10U;
    } while (uval > 0U);

    if (neg)
    {
        tmp[--i] = '-';
    }

    return &tmp[i];
}

/**
 * @brief Преобразует целое число в строку.
 * @param buf Буфер данных для чтения или записи.
 * @param value Обрабатываемое значение.
 * @return Указатель на строку результата.
 */
char *AppItoa(char *buf, long value)
{
    char tmp[16];
    char *digits = itoa_core(tmp, sizeof(tmp), value);
    char *p = buf;

    while (*digits)
    {
        *p++ = *digits++;
    }
    *p = '\0';
    return buf;
}

/**
 * @brief Форматирует вещественное число с заданной точностью.
 * @param out Буфер результата.
 * @param f Исходное вещественное число.
 * @param precision Число знаков после десятичной точки.
 * @return Указатель на строку результата.
 */
char *AppFtoa(char *out, double f, int precision)
{
    static const long pow10[] = {1, 10, 100, 1000, 10000, 100000, 1000000, 10000000, 100000000};
    char *ret = out;
    if (!isfinite(f) || fabs(f) >= -(double)LONG_MIN ||
        precision < 0 || (size_t)precision >= sizeof(pow10) / sizeof(pow10[0])) {
        *out = '\0';
        return ret;
    }
    if (signbit(f)) *out++ = '-';
    double magnitude = fabs(f);
    long whole = (long)magnitude;
    AppItoa(out, whole);
    if (!precision) return ret;
    while (*out) { out++; }
    *out++ = '.';
    long frac = (long)((magnitude - (double)whole) * (double)pow10[precision]);
    for (long place = pow10[precision - 1]; place; place /= 10) {
        *out++ = (char)('0' + frac / place);
        frac %= place;
    }
    *out = '\0';
    return ret;
}

/**
 * @brief Форматирует байт в шестнадцатеричном виде.
 * @param buffer Буфер данных для чтения или записи.
 * @param v Обрабатываемое значение.
 * @return Указатель на строку результата.
 */
char *AppUint8ToHex(char *buffer, uint8_t v)
{
    buffer[0] = '0';
    buffer[1] = 'x';
    buffer[2] = kHexDigits[(v >> 4) & 0x0F];
    buffer[3] = kHexDigits[v & 0x0F];
    buffer[4] = '\0';
    return buffer;
}

/**
 * @brief Форматирует 16-битное число в шестнадцатеричном виде.
 * @param buffer Буфер данных для чтения или записи.
 * @param v Обрабатываемое значение.
 * @return Указатель на строку результата.
 */
char *AppUint16ToHex(char *buffer, uint16_t v)
{
    buffer[0] = '0';
    buffer[1] = 'x';
    buffer[2] = kHexDigits[(v >> 12) & 0x0F];
    buffer[3] = kHexDigits[(v >> 8) & 0x0F];
    buffer[4] = kHexDigits[(v >> 4) & 0x0F];
    buffer[5] = kHexDigits[v & 0x0F];
    buffer[6] = '\0';
    return buffer;
}

/**
 * @brief Форматирует 32-битное число в шестнадцатеричном виде.
 * @param buffer Буфер данных для чтения или записи.
 * @param v Обрабатываемое значение.
 * @return Указатель на строку результата.
 */
char *AppUint32ToHex(char *buffer, uint32_t v)
{
    int i;
    buffer[0] = '0';
    buffer[1] = 'x';
    for (i = 0; i < 8; i++)
    {
        buffer[2 + i] = kHexDigits[(v >> (28 - 4 * i)) & 0x0F];
    }
    buffer[10] = '\0';
    return buffer;
}

/**
 * @brief Форматирует IPv4-адрес строкой.
 * @param buffer Буфер данных для чтения или записи.
 * @param ip IPv4-адрес из четырёх октетов.
 * @return Указатель на строку результата.
 */
char *AppIpToString(char *buffer, const uint8_t ip[4])
{
    char *p = buffer;
    int i;

    for (i = 0; i < 4; i++)
    {
        char tmp[4];
        char *digits = itoa_core(tmp, sizeof(tmp), ip[i]);
        while (*digits) { *p++ = *digits++; }
        if (i < 3) { *p++ = '.'; }
    }
    *p = '\0';
    return buffer;
}

/**
 * @brief Разбирает IPv4-адрес с заданным разделителем.
 * @param str Строка для обработки или передачи.
 * @param sep Разделитель октетов адреса.
 * @param ip IPv4-адрес из четырёх октетов.
 * @return true при успешном разборе.
 */
bool AppParseIpAddress(const char *str, char sep, uint8_t ip[4])
{
    uint8_t tmp[4];
    for (unsigned i = 0; i < 4; i++)
    {
        if (*str < '0' || *str > '9') { return false; }
        unsigned val = 0;
        do {
            val = val * 10U + (unsigned)(*str++ - '0');
            if (val > 255U) { return false; }
        } while (*str >= '0' && *str <= '9');
        tmp[i] = (uint8_t)val;
        if (i == 3U) {
            if (*str != '\0') { return false; }
        } else {
            if (*str == '\0' || *str != sep) { return false; }
            ++str;
        }
    }

    memcpy(ip, tmp, 4);
    return true;
}
