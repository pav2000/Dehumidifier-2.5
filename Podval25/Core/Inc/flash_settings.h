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

/** Описывает загрузку и сохранение настроек и счётчиков наработки. */

#ifndef FLASH_SETTINGS_H
#define FLASH_SETTINGS_H

#include <stdbool.h>
#include "app_config.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief Загружает настройки из внутренней Flash.
 * @return true при успешной загрузке.
 */
bool FlashSettings_Load(void);

/**
 * @brief Загружает настройки и сообщает о повреждении записи.
 * @param corrupt Выход для признака повреждения записи.
 * @return true при действительной записи.
 */
bool FlashSettings_LoadChecked(bool *corrupt);

/**
 * @brief Сохраняет текущие настройки во Flash.
 * @return true при успешном сохранении.
 */
bool FlashSettings_Save(void);
/**
 * @brief Записывает переданные настройки во внутреннюю Flash.
 * @param config Указатель на настройки устройства.
 * @return true при успешной записи.
 */
bool FlashSettings_SaveData(const type_setting_eeprom *config);

/** Источник данных о наработке. */
typedef enum
{
    APP_RUNTIME_DEFAULT, /**< Заводская наработка. */ APP_RUNTIME_FLASH, /**< Наработка из Flash. */ APP_RUNTIME_BACKUP /**< Наработка из резервных регистров. */
} AppRuntimeSource;

/** Состояние хранилищ наработки. */
typedef struct
{
    AppRuntimeSource source; /**< Источник восстановленной наработки. */
    bool backupValid; /**< Признак действительной резервной копии. */
    bool flashValid; /**< Признак действительной записи Flash. */
} AppRuntimeStorage;

/**
 * @brief Восстанавливает наработку из доступного хранилища.
 * @param flashValid Признак действительной записи Flash.
 */
void FlashSettings_RestoreRuntime(bool flashValid);
/**
 * @brief Сохраняет наработку в резервных регистрах.
 * @param config Указатель на настройки устройства.
 */
void FlashSettings_SaveRuntimeBackup(const type_setting_eeprom *config);
/**
 * @brief Читает сведения об источнике наработки.
 * @return Состояние хранилища наработки.
 */
AppRuntimeStorage FlashSettings_RuntimeStorage(void);
/**
 * @brief Проверяет необходимость сохранения наработки во Flash.
 * @return true, если сохранение требуется.
 */
bool FlashSettings_RuntimeSaveDue(void);

/**
 * @brief Читает слова наработки из резервных регистров.
 * @param words Выход для пяти резервных слов.
 */
void AppRuntime_ReadBackup(uint16_t words[5]);
/**
 * @brief Записывает слова наработки в резервные регистры.
 * @param words Пять слов для записи.
 */
void AppRuntime_WriteBackup(const uint16_t words[5]);

#ifdef __cplusplus
}
#endif

#endif
