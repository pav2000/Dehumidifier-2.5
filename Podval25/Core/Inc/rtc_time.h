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

/** Предоставляет чтение и запись календарного времени RTC. */

#ifndef RTC_TIME_H
#define RTC_TIME_H

#include <stdint.h>
#include <stdbool.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Читает календарное время из RTC.
 * @param out Выход для календарного времени.
 * @return true при успешном чтении.
 */
bool AppRtc_GetTime(struct tm *out);
/**
 * @brief Проверяет достоверность календарного времени.
 * @param time Входное календарное время.
 * @return true при допустимом времени.
 */
bool AppRtc_IsTimeValid(const struct tm *time);

/** Возвращает ход часов в секундах между двумя отсчётами. */
int32_t AppRtc_ElapsedSeconds(const struct tm *first, const struct tm *last);
/**
 * @brief Восстанавливает дату часов из резервного регистра.
 * @param lostPower Признак потери питания RTC.
 */
void AppRtc_RestoreDate(bool lostPower);

/**
 * @brief Читает упакованную дату из резервного регистра.
 * @return Упакованная дата или ноль.
 */
uint16_t AppRtc_ReadSavedDate(void);
/**
 * @brief Записывает упакованную дату в резервный регистр.
 * @param packedDate Дата в упакованном формате.
 */
void AppRtc_WriteSavedDate(uint16_t packedDate);

/**
 * @brief Устанавливает календарное время RTC.
 * @param in Входное календарное время.
 * @return true при успешной записи.
 */
bool AppRtc_SetTime(const struct tm *in);

/**
 * @brief Читает местное время в секундах от эпохи.
 * @param outSeconds Выход для местного времени, с от эпохи.
 * @return true при успешном чтении.
 */
bool AppRtc_GetLocalUnixTime(uint32_t *outSeconds);
/**
 * @brief Устанавливает RTC по местному времени от эпохи.
 * @param seconds Местное время, с от эпохи.
 * @return true при успешной записи.
 */
bool AppRtc_SetLocalUnixTime(uint32_t seconds);

#ifdef __cplusplus
}
#endif

#endif
