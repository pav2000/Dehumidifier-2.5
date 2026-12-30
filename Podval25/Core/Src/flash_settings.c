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

/** Читает и записывает настройки во внутреннюю Flash и резервные регистры. */

#include <stddef.h>
#include <string.h>
#include "flash_settings.h"
#include "app_diag.h"
#include "stm32f1xx_hal.h"

#define SETTINGS_MAGIC   0x50444631UL
#define SETTINGS_VERSION 5U

extern uint8_t __settings_flash_start[]; /**< Начало области внутренней Flash для настроек. */

/** Основная часть записи настроек Flash. */
typedef struct
{
    uint32_t magic; /**< Сигнатура записи настроек. */
    uint32_t hourUnit, /**< Наработка блока в интервалах учёта. */ hourMotor, /**< Наработка двигателя в интервалах учёта. */ hourHeat; /**< Наработка нагревателя в интервалах учёта. */
    char name[24]; /**< Имя устройства. */
    uint8_t ip[4], /**< IPv4-адрес, четыре октета. */ dns[4], /**< IPv4-адрес DNS-сервера. */ gateway[4], /**< IPv4-адрес шлюза. */ mask[4]; /**< Маска подсети, четыре октета. */
    uint16_t flags, /**< Битовые флаги состояния. */ minCurrent, /**< Нижний порог тока, мА. */ maxCurrent, /**< Верхний порог тока, мА. */ offset; /**< Нулевое смещение датчика тока, 0,1 мВ. */
    int16_t tempIn, /**< Внутренняя температура или её поправка, 0,01 °C. */ tempOut, /**< Наружная температура или её поправка, 0,01 °C. */ humIn, /**< Поправка внутренней влажности, 0,01 %. */ humOut; /**< Поправка наружной влажности, 0,01 %. */
    uint16_t size; /**< Размер записи, байт. */
    uint8_t version, /**< Версия формата записи. */ mode; /**< Режим работы. */
} SettingsData;

/** Полная запись настроек Flash. */
typedef struct
{
    SettingsData data; /**< Основные данные настроек. */
    uint8_t averageWindow; /**< Число корректных замеров для усреднения. */
    uint8_t reserved[3]; /**< Резерв байтов формата записи. */
    char ntpServer[64]; /**< IPv4-адрес или имя NTP-сервера. */
    int16_t timezoneMinutes; /**< Смещение часового пояса, мин. */
    uint16_t tailReserved[2]; /**< Резерв слов формата записи. */
    uint16_t crc; /**< Контрольная сумма записи. */
} SettingsRecord;

_Static_assert(sizeof(SettingsData) == 76, "Unexpected settings prefix layout");
_Static_assert(sizeof(SettingsRecord) == 152, "Unexpected settings format layout");
_Static_assert(offsetof(SettingsRecord, crc) == 150, "Unexpected settings CRC offset");
_Static_assert(sizeof(SettingsRecord) <= FLASH_PAGE_SIZE, "Settings exceed reserved page");

/**
 * @brief Вычисляет контрольную сумму записи настроек.
 * @param record Данные для вычисления CRC16.
 * @param length Размер данных, байт.
 * @return Контрольная сумма CRC16.
 */
static uint16_t Crc16(const void *record, size_t length)
{
    const uint8_t *bytes = (const uint8_t *)record;
    /* CRC16 вычисляется побайтно с полиномом 0x1021. */
    uint16_t crc = UINT16_MAX;
    for (size_t i = 0; i < length; ++i)
    {
        crc ^= (uint16_t)bytes[i] << 8;
        for (unsigned bit = 0; bit < 8; ++bit)
        {
            crc = (uint16_t)((crc << 1) ^ ((crc & 0x8000U) ? 0x1021U : 0U));
        }
    }
    return crc;
}

static AppRuntimeStorage s_runtimeStorage; /**< Сведения о выбранном источнике наработки. */
static uint32_t s_flashUnitTicks; /**< Наработка блока при последней записи Flash. */

/**
 * @brief Вычисляет контрольную сумму резервных регистров.
 * @param words Пять слов для записи.
 * @return Контрольная сумма.
 */
static uint16_t BackupCrc(const uint16_t words[5])
{
    uint8_t data[8];
    for (unsigned i = 0; i < 4; ++i)
    {
        data[2U * i] = (uint8_t)words[i];
        data[2U * i + 1U] = (uint8_t)(words[i] >> 8);
    }
    return Crc16(data, sizeof(data));
}

/**
 * @brief Переводит часы наработки в интервалы учёта.
 * @param hours Часы или интервалы учёта наработки.
 * @return Число интервалов.
 */
static uint32_t HoursToTicks(uint32_t hours)
{
    uint64_t ticks = (uint64_t)hours * 3600000U / APP_TIME_SCAN_SENSOR;
    return ticks > UINT32_MAX ? UINT32_MAX : (uint32_t)ticks;
}

/**
 * @brief Переводит интервалы учёта в часы наработки.
 * @param ticks Часы или интервалы учёта наработки.
 * @return Число часов.
 */
static uint32_t TicksToHours(uint32_t ticks)
{
    return (uint32_t)((uint64_t)ticks * APP_TIME_SCAN_SENSOR / 3600000U);
}

/**
 * @brief Восстанавливает наработку из доступного хранилища.
 * @param flashValid Признак действительной записи Flash.
 */
void FlashSettings_RestoreRuntime(bool flashValid)
{
    s_flashUnitTicks = setting.hour_unit;
    uint16_t words[5];
    AppRuntime_ReadBackup(words);
    /* Контрольная сумма отличает сохранённую наработку от повреждённой копии. */
    bool valid = words[4] == BackupCrc(words);
    s_runtimeStorage = (AppRuntimeStorage){
        .source = valid ? APP_RUNTIME_BACKUP : (flashValid ? APP_RUNTIME_FLASH : APP_RUNTIME_DEFAULT),
        .backupValid = valid,
        .flashValid = flashValid
    };
    if (valid)
    {
        uint32_t unit = HoursToTicks(words[0] | ((uint32_t)words[1] << 16));
        uint32_t motor = HoursToTicks(words[2]);
        uint32_t heat = HoursToTicks(words[3]);

        if (unit > setting.hour_unit) { setting.hour_unit = unit; }
        if (motor > setting.hour_motor) { setting.hour_motor = motor; }
        if (heat > setting.hour_heat) { setting.hour_heat = heat; }
    }
}

/**
 * @brief Сохраняет наработку в резервных регистрах.
 * @param config Указатель на настройки устройства.
 */
void FlashSettings_SaveRuntimeBackup(const type_setting_eeprom *config)
{
    uint32_t unit = TicksToHours(config->hour_unit);
    uint32_t motor = TicksToHours(config->hour_motor);
    uint32_t heat = TicksToHours(config->hour_heat);
    uint16_t words[5] = {
        (uint16_t)unit, (uint16_t)(unit >> 16),
        motor > UINT16_MAX ? UINT16_MAX : (uint16_t)motor,
        heat > UINT16_MAX ? UINT16_MAX : (uint16_t)heat,
        0
    };
    words[4] = BackupCrc(words);
    AppRuntime_WriteBackup(words);
    uint16_t verify[5];
    AppRuntime_ReadBackup(verify);
    s_runtimeStorage.backupValid = memcmp(verify, words, sizeof(words)) == 0;
}

/**
 * @brief Читает сведения об источнике наработки.
 * @return Состояние хранилища наработки.
 */
AppRuntimeStorage FlashSettings_RuntimeStorage(void)
{
    return s_runtimeStorage;
}

/**
 * @brief Проверяет необходимость сохранения наработки во Flash.
 * @return true, если сохранение требуется.
 */
bool FlashSettings_RuntimeSaveDue(void)
{
    return setting.hour_unit - s_flashUnitTicks >= 86400000U / APP_TIME_SCAN_SENSOR;
}

/**
 * @brief Загружает настройки из внутренней Flash.
 * @return true при успешной загрузке.
 */
bool FlashSettings_Load(void)
{
    bool corrupt;
    return FlashSettings_LoadChecked(&corrupt);
}

/**
 * @brief Загружает настройки и сообщает о повреждении записи.
 * @param corrupt Выход для признака повреждения записи.
 * @return true при действительной записи.
 */
bool FlashSettings_LoadChecked(bool *corrupt)
{
    SettingsRecord record;
    *corrupt = false;
    memcpy(&record, __settings_flash_start, sizeof(record));
    AppState_LoadDefaults();

    /* Пустую страницу отличаем от повреждённой записи для диагностики. */
    if (record.data.magic != SETTINGS_MAGIC || record.data.mode >= APP_NUM_SETTING)
    {
        const uint8_t *bytes = (const uint8_t *)&record;
        bool blank = true;
        for (size_t i = 0; i < sizeof(record); ++i) { blank &= bytes[i] == 0xffU; }
        *corrupt = !blank;
        AppDiag_Write(APP_DIAG_EVENT_CONFIG,
                      blank ? APP_DIAG_OK : APP_DIAG_CFG_INVALID, 0);
        return false;
    }

    /* Перед применением проверяем формат, CRC и допустимые диапазоны. */
    if (record.data.version == SETTINGS_VERSION && record.data.size == sizeof(record) &&
             record.crc == Crc16(&record, offsetof(SettingsRecord, crc)) &&
             record.averageWindow >= APP_AVERAGE_MIN && record.averageWindow <= APP_AVERAGE_MAX &&
             record.timezoneMinutes >= -720 && record.timezoneMinutes <= 840)
    {
        setting.averageWindow = record.averageWindow;
    }
    else
    {
        *corrupt = true;
        AppDiag_Write(APP_DIAG_EVENT_CONFIG, APP_DIAG_CFG_INVALID, record.data.version);
        return false;
    }

    memcpy(setting.name, record.data.name, sizeof(setting.name));
    setting.name[sizeof(setting.name) - 1] = '\0';
    memcpy(setting.ip, record.data.ip, sizeof(setting.ip));
    memcpy(setting.dns, record.data.dns, sizeof(setting.dns));
    memcpy(setting.gateway, record.data.gateway, sizeof(setting.gateway));
    memcpy(setting.mask, record.data.mask, sizeof(setting.mask));
    setting.mode = (TYPE_MODE)record.data.mode;
    setting.flag = record.data.flags;
    setting.hour_unit = record.data.hourUnit;
    setting.hour_motor = record.data.hourMotor;
    setting.hour_heat = record.data.hourHeat;
    setting.CurMin = record.data.minCurrent;
    setting.CurMax = record.data.maxCurrent;
    setting.constACS758 = record.data.offset;
    setting.eTIN = record.data.tempIn;
    setting.eTOUT = record.data.tempOut;
    setting.eHIN = record.data.humIn;
    setting.eHOUT = record.data.humOut;
    memcpy(setting.ntpServer, record.ntpServer, sizeof(setting.ntpServer));
    setting.ntpServer[sizeof(setting.ntpServer) - 1] = '\0';
    setting.timezoneMinutes = record.timezoneMinutes;
    AppDiag_Write(APP_DIAG_EVENT_CONFIG, APP_DIAG_OK, record.data.version);
    return true;
}

/**
 * @brief Сохраняет текущие настройки во Flash.
 * @return true при успешном сохранении.
 */
bool FlashSettings_Save(void)
{
    type_setting_eeprom config;
    AppState_CopySettings(&config);
    return FlashSettings_SaveData(&config);
}

static AppDiagObservation saveObservation; /**< Состояние регистрации результатов записи Flash. */
static bool flashNeedsLock; /**< Признак необходимости блокировки Flash. */

/**
 * @brief Регистрирует результат операции записи Flash.
 * @param stage Идентификатор этапа операции.
 * @param status Код состояния операции.
 * @return true при успехе.
 */
static bool SaveResult(unsigned stage, HAL_StatusTypeDef status)
{
    if (stage == 0 || stage >= 3) { s_runtimeStorage.flashValid = stage == 0; }
    AppDiagCode code = stage ? APP_DIAG_CFG_SAVE : APP_DIAG_OK;
    if (saveObservation.seen && saveObservation.code == APP_DIAG_OK && code == APP_DIAG_OK)
        AppDiag_Write(APP_DIAG_EVENT_CONFIG_SAVE, APP_DIAG_OK, 0);
    else
        AppDiag_Observe(&saveObservation, APP_DIAG_EVENT_CONFIG_SAVE, code,
                        (stage << 8) | (uint32_t)status);
    return code == APP_DIAG_OK;
}

/**
 * @brief Записывает переданные настройки во внутреннюю Flash.
 * @param config Указатель на настройки устройства.
 * @return true при успешной записи.
 */
bool FlashSettings_SaveData(const type_setting_eeprom *config)
{
    if ((unsigned)config->mode >= APP_NUM_SETTING || config->averageWindow < APP_AVERAGE_MIN ||
        config->averageWindow > APP_AVERAGE_MAX) { return SaveResult(1, HAL_ERROR); }

    SettingsRecord record = {
        .data = {
            .magic = SETTINGS_MAGIC, .size = sizeof(record), .version = SETTINGS_VERSION,
            .mode = (uint8_t)config->mode, .flags = config->flag,
            .hourUnit = config->hour_unit, .hourMotor = config->hour_motor, .hourHeat = config->hour_heat,
            .minCurrent = config->CurMin, .maxCurrent = config->CurMax, .offset = config->constACS758,
            .tempIn = config->eTIN, .tempOut = config->eTOUT,
            .humIn = config->eHIN, .humOut = config->eHOUT
        },
        .averageWindow = config->averageWindow,
        .timezoneMinutes = config->timezoneMinutes,
    };
    memcpy(record.ntpServer, config->ntpServer, sizeof(record.ntpServer));
    memcpy(record.data.name, config->name, sizeof(record.data.name) - 1);
    memcpy(record.data.ip, config->ip, sizeof(record.data.ip));
    memcpy(record.data.dns, config->dns, sizeof(record.data.dns));
    memcpy(record.data.gateway, config->gateway, sizeof(record.data.gateway));
    memcpy(record.data.mask, config->mask, sizeof(record.data.mask));
    record.crc = Crc16(&record, offsetof(SettingsRecord, crc));

    if (flashNeedsLock)
    {
        HAL_StatusTypeDef lock = HAL_FLASH_Lock();
        if (lock != HAL_OK) { return SaveResult(5, lock); }
        flashNeedsLock = false;
    }
    /* Не стираем страницу, если данные уже совпадают. */
    if (memcmp(__settings_flash_start, &record, sizeof(record)) == 0)
    {
        s_flashUnitTicks = config->hour_unit;
        return saveObservation.code == APP_DIAG_OK || SaveResult(0, HAL_OK);
    }
    HAL_StatusTypeDef unlock = HAL_FLASH_Unlock();
    if (unlock != HAL_OK) { return SaveResult(2, unlock); }

    const uint32_t address = (uint32_t)(uintptr_t)__settings_flash_start;
    FLASH_EraseInitTypeDef page = {
        .TypeErase = FLASH_TYPEERASE_PAGES, .PageAddress = address, .NbPages = 1
    };
    uint32_t pageError;
    HAL_StatusTypeDef result = HAL_FLASHEx_Erase(&page, &pageError);
    unsigned failureStage = result == HAL_OK ? 4U : 3U;
    /* Flash STM32F1 программируется полусловами после стирания страницы. */
    for (size_t offset = 0; result == HAL_OK && offset < sizeof(record); offset += sizeof(uint16_t))
    {
        uint16_t halfword;
        memcpy(&halfword, (const uint8_t *)&record + offset, sizeof(halfword));
        result = HAL_FLASH_Program(FLASH_TYPEPROGRAM_HALFWORD, address + (uint32_t)offset, halfword);
    }

    HAL_StatusTypeDef lockResult = HAL_FLASH_Lock();
    flashNeedsLock = lockResult != HAL_OK;
    if (result != HAL_OK) { return SaveResult(failureStage, result); }
    if (lockResult != HAL_OK) { return SaveResult(5, lockResult); }
    if (memcmp(__settings_flash_start, &record, sizeof(record)) != 0)
    {
        return SaveResult(6, HAL_ERROR);
    }

    s_flashUnitTicks = config->hour_unit;
    return SaveResult(0, HAL_OK);
}
