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

/** Координирует сохранение настроек, наработки и перезагрузку. */

#include "persistence.h"
#include "control.h"
#include "flash_settings.h"
#include "main.h"

static uint32_t s_savedRevision; /**< Версия сохранённых настроек. */
static uint32_t s_lastSaveFailure; /**< Метка неудачной попытки сохранения, мс. */
static bool s_saveFailed; /**< Признак ошибки сохранения. */
static bool s_rebootFailed; /**< Признак отказа подготовки перезагрузки. */
static uint32_t s_lastRuntimeBackup; /**< Метка резервного сохранения наработки. */
static uint32_t s_lastFlashSave; /**< Метка последней записи наработки во Flash. */

/**
 * @brief Проверяет наличие несохранённых настроек.
 * @return true, если сохранение ожидается.
 */
bool Persistence_SavePending(void)
{
    uint32_t revision = s_savedRevision;
    bool reset;
    bool queued = Control_SettingsCommandPending();
    bool pending = Control_CopyPendingSave(&revision, NULL, &reset);
    return pending || queued;
}

/**
 * @brief Проверяет состояние ошибки сохранения.
 * @return true при ошибке.
 */
bool Persistence_SaveFailed(void)
{
    return s_saveFailed;
}

/**
 * @brief Проверяет отказ подготовки перезагрузки.
 * @return true при отказе.
 */
bool Persistence_RebootFailed(void)
{
    return s_rebootFailed;
}

/**
 * @brief Сбрасывает признак отказа перезагрузки.
 */
void Persistence_ClearRebootFailure(void)
{
    s_rebootFailed = false;
}

/**
 * @brief Обслуживает сохранение настроек и запрос перезагрузки.
 * @param now Монотонная метка времени, мс.
 * @param uptimeSeconds Время работы устройства, с.
 * @return true, если инициирована перезагрузка.
 */
bool Persistence_Poll(uint32_t now, uint32_t uptimeSeconds)
{
    type_setting_eeprom config;
    bool reset;
    uint32_t revision = s_savedRevision;
    bool pending = Control_CopyPendingSave(&revision, NULL, &reset);
    bool dailyDue = uptimeSeconds - s_lastFlashSave >= 86400U || FlashSettings_RuntimeSaveDue();
    if (uptimeSeconds - s_lastRuntimeBackup >= 3600U)
    {
        Control_UpdateRuntime();
        AppState_CopySettings(&config);
        FlashSettings_SaveRuntimeBackup(&config);
        s_lastRuntimeBackup = uptimeSeconds;
    }
    if ((pending || dailyDue) &&
        (!s_saveFailed || now - s_lastSaveFailure >= (pending ? 1000U : 60000U)))
    {
        if (reset)
        {
            revision = s_savedRevision;
            Control_CopyPendingSave(&revision, &config, &reset);
        }
        else
        {
            if (dailyDue) { Control_UpdateRuntime(); }
            AppState_CopySettings(&config);
        }
        s_saveFailed = !FlashSettings_SaveData(&config);
        if (s_saveFailed)
        {
            s_lastSaveFailure = HAL_GetTick();
            if (reset)
            {
                s_rebootFailed = true;
                Control_CancelPendingReset();
            }
        }
        else
        {
            s_savedRevision = revision;
            s_lastFlashSave = uptimeSeconds;
            if (reset) { NVIC_SystemReset(); return true; }
        }
    }
    return false;
}
