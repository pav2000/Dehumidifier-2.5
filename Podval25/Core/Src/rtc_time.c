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

/** Преобразует календарное время и работает с часами RTC. */

#include "rtc_time.h"
#include "main.h"

extern RTC_HandleTypeDef hrtc; /**< Дескриптор часов реального времени. */
static uint16_t s_savedDate; /**< Упакованная дата из резервного регистра. */

/**
 * @brief Преобразует календарную дату в число дней от эпохи.
 * @param y Координата на экране, пиксели.
 * @param m Номер месяца.
 * @param d День месяца.
 * @return Число дней от 1970-01-01.
 */
static int64_t days_from_civil(int y, unsigned m, unsigned d)
{
    /* Март принимается за начало года для расчёта високосных дней. */
    y -= (m <= 2) ? 1 : 0;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153 * (m + ((m > 2) ? -3 : 9)) + 2) / 5 + d - 1;
    unsigned doe = yoe * 365U + yoe / 4U - yoe / 100U + doy;
    return era * 146097 + (int64_t)doe - 719468;
}

/**
 * @brief Преобразует число дней от эпохи в календарную дату.
 * @param z Число дней от эпохи.
 * @param y Координата на экране, пиксели.
 * @param m Номер месяца.
 * @param d День месяца.
 */
static void civil_from_days(int64_t z, int *y, unsigned *m, unsigned *d)
{
    /* Смещаем начало отсчёта к мартовской календарной эпохе. */
    z += 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned doe = (unsigned)(z - era * 146097);
    unsigned yoe = (doe - doe / 1460U + doe / 36524U - doe / 146096U) / 365U;
    int64_t yy = (int64_t)yoe + era * 400;
    unsigned doy = doe - (365U * yoe + yoe / 4U - yoe / 100U);
    unsigned mp = (5U * doy + 2U) / 153U;
    unsigned dd = doy - (153U * mp + 2U) / 5U + 1U;
    unsigned mm = mp + ((mp < 10U) ? 3U : (unsigned)-9);
    *y = (int)(yy + ((mm <= 2U) ? 1 : 0));
    *m = mm;
    *d = dd;
}

/**
 * @brief Проверяет допустимость календарной даты и времени.
 * @param time Входное календарное время.
 * @return true при допустимых значениях.
 */
static bool CalendarValid(const struct tm *time)
{
    static const uint8_t monthDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (time->tm_year < 100 || time->tm_year > 199 || (unsigned)time->tm_mon >= 12U ||
        (unsigned)time->tm_hour >= 24U || (unsigned)time->tm_min >= 60U ||
        (unsigned)time->tm_sec >= 60U)
    {
        return false;
    }
    int days = monthDays[time->tm_mon] + (time->tm_mon == 1 && time->tm_year % 4 == 0);
    return time->tm_mday >= 1 && time->tm_mday <= days;
}

/**
 * @brief Сохраняет дату в резервном регистре.
 * @param date Дата в упакованном формате.
 */
static void SaveDate(uint16_t date)
{
    AppRtc_WriteSavedDate(date);
    s_savedDate = AppRtc_ReadSavedDate() == date ? date : 0;
}

/**
 * @brief Кодирует календарную дату для резервного регистра.
 * @param time Входное календарное время.
 * @return Упакованная дата.
 */
static uint16_t PackDate(const struct tm *time)
{
    return (uint16_t)(((unsigned)(time->tm_year - 100) << 9) |
                      ((unsigned)(time->tm_mon + 1) << 5) | (unsigned)time->tm_mday);
}

/**
 * @brief Восстанавливает дату часов из резервного регистра.
 * @param lostPower Признак потери питания RTC.
 */
void AppRtc_RestoreDate(bool lostPower)
{
    uint16_t packed = lostPower ? 0 : AppRtc_ReadSavedDate();
    struct tm date = {
        .tm_year = 100 + (packed >> 9),
        .tm_mon = ((packed >> 5) & 15) - 1,
        .tm_mday = packed & 31
    };
    if (!CalendarValid(&date))
    {
        SaveDate(0);
        return;
    }

    hrtc.DateToUpdate.Year = (uint8_t)(date.tm_year - 100);
    hrtc.DateToUpdate.Month = (uint8_t)(date.tm_mon + 1);
    hrtc.DateToUpdate.Date = (uint8_t)date.tm_mday;
    s_savedDate = packed;
}

/**
 * @brief Проверяет достоверность календарного времени.
 * @param time Входное календарное время.
 * @return true при допустимом времени.
 */
bool AppRtc_IsTimeValid(const struct tm *time)
{
    return s_savedDate != 0 && CalendarValid(time);
}

static int32_t SecondsOfDay(const struct tm *time)
{
    return time->tm_hour * 3600L + time->tm_min * 60L + time->tm_sec;
}

int32_t AppRtc_ElapsedSeconds(const struct tm *first, const struct tm *last)
{
    const int32_t secondsPerDay = 86400;
    int32_t elapsed = SecondsOfDay(last) - SecondsOfDay(first);
    if (CalendarValid(first) && CalendarValid(last))
    {
        int64_t days = days_from_civil(last->tm_year + 1900, last->tm_mon + 1, last->tm_mday) -
                       days_from_civil(first->tm_year + 1900, first->tm_mon + 1, first->tm_mday);
        /* За короткую проверку возможен только переход на следующие сутки. */
        if (days < 0 || days > 1) { return -1; }
        return elapsed + (int32_t)days * secondsPerDay;
    }

    /* Проверка хода доступна и до установки календарной даты. */
    return elapsed < 0 ? elapsed + secondsPerDay : elapsed;
}

/**
 * @brief Читает календарное время из RTC.
 * @param out Выход для календарного времени.
 * @return true при успешном чтении.
 */
bool AppRtc_GetTime(struct tm *out)
{
    RTC_TimeTypeDef sTime = {0};
    RTC_DateTypeDef sDate = {0};
    int64_t days;

    /* Чтение даты после времени освобождает теневые регистры RTC. */
    if (HAL_RTC_GetTime(&hrtc, &sTime, RTC_FORMAT_BIN) != HAL_OK)
    {
        return false;
    }
    if (HAL_RTC_GetDate(&hrtc, &sDate, RTC_FORMAT_BIN) != HAL_OK)
    {
        return false;
    }

    out->tm_hour = sTime.Hours;
    out->tm_min  = sTime.Minutes;
    out->tm_sec  = sTime.Seconds;
    out->tm_year = (int)sDate.Year + 100;
    out->tm_mon  = (int)sDate.Month - 1;
    out->tm_mday = (int)sDate.Date;
    out->tm_isdst = 0;

    out->tm_wday = 0;
    if (CalendarValid(out))
    {
        days = days_from_civil((int)sDate.Year + 2000, sDate.Month, sDate.Date);
        out->tm_wday = (int)(((days % 7) + 7 + 4) % 7);
        if (s_savedDate && s_savedDate != PackDate(out)) { SaveDate(PackDate(out)); }
    }
    out->tm_yday = 0;

    return true;
}

/**
 * @brief Устанавливает календарное время RTC.
 * @param in Входное календарное время.
 * @return true при успешной записи.
 */
bool AppRtc_SetTime(const struct tm *in)
{
    if (!CalendarValid(in)) { return false; }
    RTC_TimeTypeDef sTime = {0};
    RTC_DateTypeDef sDate = {0};
    int64_t days;
    int y = in->tm_year + 1900;
    unsigned m = (unsigned)(in->tm_mon + 1);
    unsigned d = (unsigned)in->tm_mday;

    sTime.Hours   = (uint8_t)in->tm_hour;
    sTime.Minutes = (uint8_t)in->tm_min;
    sTime.Seconds = (uint8_t)in->tm_sec;

    sDate.Year  = (uint8_t)(y - 2000);
    sDate.Month = (uint8_t)m;
    sDate.Date  = (uint8_t)d;
    days = days_from_civil(y, m, d);
    sDate.WeekDay = (uint8_t)(((days % 7) + 7 + 4) % 7);

    /* Сбрасываем признак даты до завершения обеих операций записи. */
    SaveDate(0);
    if (HAL_RTC_SetTime(&hrtc, &sTime, RTC_FORMAT_BIN) != HAL_OK)
    {
        return false;
    }
    if (HAL_RTC_SetDate(&hrtc, &sDate, RTC_FORMAT_BIN) != HAL_OK)
    {
        return false;
    }
    SaveDate(PackDate(in));
    return s_savedDate != 0;
}

/**
 * @brief Читает местное время в секундах от эпохи.
 * @param outSeconds Выход для местного времени, с от эпохи.
 * @return true при успешном чтении.
 */
bool AppRtc_GetLocalUnixTime(uint32_t *outSeconds)
{
    struct tm t;

    if (!AppRtc_GetTime(&t) || !AppRtc_IsTimeValid(&t))
    {
        return false;
    }

    *outSeconds = (uint32_t)(days_from_civil(t.tm_year + 1900, (unsigned)(t.tm_mon + 1), (unsigned)t.tm_mday) * 86400
                             + t.tm_hour * 3600 + t.tm_min * 60 + t.tm_sec);
    return true;
}

/**
 * @brief Устанавливает RTC по местному времени от эпохи.
 * @param seconds Местное время, с от эпохи.
 * @return true при успешной записи.
 */
bool AppRtc_SetLocalUnixTime(uint32_t seconds)
{
    struct tm t;
    int64_t days = (int64_t)(seconds / 86400U);
    uint32_t rem = seconds % 86400U;
    int y;
    unsigned m, d;

    civil_from_days(days, &y, &m, &d);

    t.tm_year = y - 1900;
    t.tm_mon  = (int)m - 1;
    t.tm_mday = (int)d;
    t.tm_hour = (int)(rem / 3600U);
    t.tm_min  = (int)((rem % 3600U) / 60U);
    t.tm_sec  = (int)(rem % 60U);
    t.tm_isdst = 0;

    return AppRtc_SetTime(&t);
}
