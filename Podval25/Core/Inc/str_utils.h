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

/** Предоставляет преобразование чисел и IPv4-адресов в строки и обратно. */

#ifndef STR_UTILS_H
#define STR_UTILS_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Преобразует целое число в строку.
 * @param buf Буфер данных для чтения или записи.
 * @param value Обрабатываемое значение.
 * @return Указатель на строку результата.
 */
char *AppItoa(char *buf, long value);

/**
 * @brief Форматирует вещественное число с заданной точностью.
 * @param out Буфер результата.
 * @param f Исходное вещественное число.
 * @param precision Число знаков после десятичной точки.
 * @return Указатель на строку результата.
 */
char *AppFtoa(char *out, double f, int precision);

/**
 * @brief Форматирует байт в шестнадцатеричном виде.
 * @param buffer Буфер данных для чтения или записи.
 * @param v Обрабатываемое значение.
 * @return Указатель на строку результата.
 */
char *AppUint8ToHex(char *buffer, uint8_t v);
/**
 * @brief Форматирует 16-битное число в шестнадцатеричном виде.
 * @param buffer Буфер данных для чтения или записи.
 * @param v Обрабатываемое значение.
 * @return Указатель на строку результата.
 */
char *AppUint16ToHex(char *buffer, uint16_t v);
/**
 * @brief Форматирует 32-битное число в шестнадцатеричном виде.
 * @param buffer Буфер данных для чтения или записи.
 * @param v Обрабатываемое значение.
 * @return Указатель на строку результата.
 */
char *AppUint32ToHex(char *buffer, uint32_t v);

/**
 * @brief Форматирует IPv4-адрес строкой.
 * @param buffer Буфер данных для чтения или записи.
 * @param ip IPv4-адрес из четырёх октетов.
 * @return Указатель на строку результата.
 */
char *AppIpToString(char *buffer, const uint8_t ip[4]);

/**
 * @brief Разбирает IPv4-адрес с заданным разделителем.
 * @param str Строка для обработки или передачи.
 * @param sep Разделитель октетов адреса.
 * @param ip IPv4-адрес из четырёх октетов.
 * @return true при успешном разборе.
 */
bool AppParseIpAddress(const char *str, char sep, uint8_t ip[4]);

#ifdef __cplusplus
}
#endif

#endif
