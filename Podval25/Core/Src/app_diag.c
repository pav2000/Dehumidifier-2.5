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

/** Ведёт кольцевой журнал событий и хранит результаты самотестирования. */

#include "app_diag.h"
#include "stm32f1xx_hal.h"

static AppDiagRecord records[APP_DIAG_CAPACITY]; /**< Кольцевой буфер диагностических записей. */
static AppDiagRecord lastError; /**< Последняя зарегистрированная ошибка, сохраняемая при очистке журнала. */
static uint32_t next; /**< Позиция следующей записи в журнале. */
static uint16_t count; /**< Количество действительных элементов. */
static AppSelfTestSnapshot selfTest; /**< Результаты этапов самотестирования. */

_Static_assert(sizeof(AppDiagRecord) == 8U, "Diagnostic record must use 8 bytes");
_Static_assert(sizeof(records) == 2048U, "Diagnostic ring must use 2 KiB");

/**
 * @brief Защищает доступ к журналу от прерываний.
 * @return Предыдущая маска прерываний.
 */
static uint32_t Lock(void)
{
    uint32_t state = __get_PRIMASK();
    __disable_irq();
    return state;
}

/**
 * @brief Обновляет результат этапа самотестирования.
 * @param stage Идентификатор этапа операции.
 * @param status Новое состояние этапа.
 * @param code Диагностический код результата.
 * @return true, если состояние принято.
 */
bool AppSelfTest_Update(AppSelfTestStage stage, AppSelfTestStatus status, AppDiagCode code)
{
    if ((unsigned)stage >= APP_SELFTEST_COUNT ||
        (unsigned)status > APP_SELFTEST_WARNING || status == APP_SELFTEST_PENDING ||
        (status == APP_SELFTEST_ERROR ? code >= APP_DIAG_OK :
         status == APP_SELFTEST_WARNING ? code > APP_DIAG_OK : code != APP_DIAG_OK))
    {
        return false;
    }

    uint32_t state = Lock();
    AppSelfTestResult *result = &selfTest.stages[stage];
    bool changed = result->status < status && result->status < APP_SELFTEST_OK;
    if (changed)
    {
        *result = (AppSelfTestResult){ status, code };
        if (status >= APP_SELFTEST_OK)
        {
            AppDiag_Write(APP_DIAG_EVENT_SELFTEST_STAGE, code, ((uint32_t)stage << 8) | status);
            unsigned completed = 0;
            unsigned errors = 0;
            unsigned skipped = 0;
            for (unsigned i = 0; i < APP_SELFTEST_COUNT; ++i)
            {
                AppSelfTestStatus current = selfTest.stages[i].status;
                completed += current >= APP_SELFTEST_OK;
                errors += current == APP_SELFTEST_ERROR;
                skipped += current == APP_SELFTEST_SKIPPED;
            }
            if (completed == APP_SELFTEST_COUNT)
            {
                AppDiag_Write(APP_DIAG_EVENT_SELFTEST_END, APP_DIAG_OK,
                              ((uint32_t)errors << 8) | skipped);
            }
        }
    }
    __set_PRIMASK(state);
    return changed;
}

/**
 * @brief Копирует согласованный снимок самотеста.
 * @param snapshot Выход для результатов самотеста.
 */
void AppSelfTest_Read(AppSelfTestSnapshot *snapshot)
{
    uint32_t state = Lock();
    *snapshot = selfTest;
    __set_PRIMASK(state);
}

/**
 * @brief Добавляет событие в кольцевой журнал.
 * @param event Идентификатор диагностического события.
 * @param code Диагностический код результата.
 * @param parameter Дополнительные данные диагностического события.
 */
void AppDiag_Write(uint16_t event, AppDiagCode code, uint32_t parameter)
{
    AppDiagRecord record = { (int16_t)code, event, parameter };
    uint32_t state = Lock();
    records[next % APP_DIAG_CAPACITY] = record;
    ++next;
    if (count < APP_DIAG_CAPACITY) { ++count; }
    if (code < APP_DIAG_OK) { lastError = record; }
    __set_PRIMASK(state);
}

/**
 * @brief Записывает первое событие, смену результата и повторы ошибок.
 * @param observation Состояние подавления повторных событий.
 * @param event Идентификатор диагностического события.
 * @param code Диагностический код результата.
 * @param parameter Дополнительные данные диагностического события.
 */
void AppDiag_Observe(AppDiagObservation *observation, uint16_t event,
                     AppDiagCode code, uint32_t parameter)
{
    if (observation->seen && observation->code == code &&
        (code == APP_DIAG_OK || observation->parameter == parameter))
    {
        if (code != APP_DIAG_OK)
        {
            if (observation->repeats < UINT16_MAX) { ++observation->repeats; }
            uint32_t state = Lock();
            lastError = (AppDiagRecord){ (int16_t)code, event, parameter };
            __set_PRIMASK(state);
        }
        return;
    }

    if (observation->repeats)
    {
        AppDiag_Write(APP_DIAG_EVENT_REPEATS, APP_DIAG_OK,
                      ((uint32_t)event << 16) | observation->repeats);
    }
    *observation = (AppDiagObservation){ parameter, (int16_t)code, 0, true };
    AppDiag_Write(event, code, parameter);
}

/**
 * @brief Читает последнюю зарегистрированную ошибку.
 * @return Запись последней ошибки.
 */
AppDiagRecord AppDiag_LastError(void)
{
    uint32_t state = Lock();
    AppDiagRecord record = lastError;
    __set_PRIMASK(state);
    return record;
}

/**
 * @brief Читает последнюю запись журнала.
 * @param record Выход для диагностической записи.
 * @return true при наличии записи.
 */
bool AppDiag_ReadLatest(AppDiagRecord *record)
{
    uint32_t state = Lock();
    bool found = count != 0;
    if (found) { *record = records[(next - 1U) % APP_DIAG_CAPACITY]; }
    __set_PRIMASK(state);
    return found;
}

/**
 * @brief Определяет число видимых записей.
 * @return Количество записей.
 */
uint16_t AppDiag_Count(void)
{
    uint32_t state = Lock();
    uint16_t size = count;
    __set_PRIMASK(state);
    return size;
}

/**
 * @brief Читает запись по индексу от старой к новой.
 * @param index Индекс запрашиваемого элемента.
 * @param record Выход для диагностической записи.
 * @return true при успешном чтении.
 */
bool AppDiag_Read(uint16_t index, AppDiagRecord *record)
{
    uint32_t state = Lock();
    bool found = index < count;
    if (found)
    {
        uint16_t slot = (next + APP_DIAG_CAPACITY - count + index) % APP_DIAG_CAPACITY;
        *record = records[slot];
    }
    __set_PRIMASK(state);
    return found;
}

/**
 * @brief Фиксирует границы чтения журнала.
 * @return Состояние обхода журнала.
 */
AppDiagReader AppDiag_BeginRead(void)
{
    uint32_t state = Lock();
    AppDiagReader reader = { next - count, next };
    __set_PRIMASK(state);
    return reader;
}

/**
 * @brief Читает следующую запись в зафиксированных границах.
 * @param reader Состояние обхода журнала.
 * @param record Выход для диагностической записи.
 * @return true при успешном чтении.
 */
bool AppDiag_ReadNext(AppDiagReader *reader, AppDiagRecord *record)
{
    uint32_t state = Lock();
    uint32_t remaining = reader->end - reader->position;
    uint32_t age = next - reader->position;
    if (age > count)
    {
        uint32_t lost = age - count;
        reader->position += lost < remaining ? lost : remaining;
    }
    bool found = reader->position != reader->end;
    if (found)
    {
        *record = records[reader->position % APP_DIAG_CAPACITY];
        ++reader->position;
    }
    __set_PRIMASK(state);
    return found;
}

/**
 * @brief Очищает видимый журнал, сохраняя последнюю ошибку.
 */
void AppDiag_Clear(void)
{
    uint32_t state = Lock();
    count = 0;
    __set_PRIMASK(state);
}
