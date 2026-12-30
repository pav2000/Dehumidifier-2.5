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

/** Описывает установку веб-файлов во внешнюю Flash. */

#ifndef WEB_INSTALL_H
#define WEB_INSTALL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "app_diag.h"

/** Ограничения установки. */
enum {
    WEB_INSTALL_MANIFEST_LIMIT = 1536, /**< Максимальный размер манифеста, байт. */
    WEB_INSTALL_NAME_LIMIT = 95 /**< Максимальная длина имени файла. */
};

/** Состояние установки веб-файлов. */
typedef enum {
    WEB_INSTALL_IDLE, /**< Установка не активна. */
    WEB_INSTALL_ERASING, /**< Стирается внешняя Flash. */
    WEB_INSTALL_READY, /**< Хранилище готово к записи. */
    WEB_INSTALL_FAILED /**< Установка завершилась ошибкой. */
} WebInstallState;

/**
 * @brief Проверяет ход стирания и таймаут установки.
 * @param now Монотонная метка времени, мс.
 */
void WebInstall_Poll(uint32_t now);
/**
 * @brief Читает состояние установки.
 * @return Текущее состояние установки.
 */
WebInstallState WebInstall_State(void);
/**
 * @brief Проверяет наличие активной установки.
 * @return true при активной установке.
 */
bool WebInstall_Active(void);
/**
 * @brief Проверяет маркер установленных веб-файлов.
 * @return true при действительном маркере.
 */
bool WebInstall_Installed(void);
/**
 * @brief Проверяет веб-файлы при запуске.
 * @return Диагностический код результата.
 */
AppDiagCode WebInstall_CheckStartup(void);
/**
 * @brief Разбирает размер файла из строки манифеста.
 * @param text Строка с размером файла.
 * @param value Выход для размера файла, байт.
 * @return true при корректном размере.
 */
bool WebInstall_ParseSize(const char *text, uint32_t *value);
/**
 * @brief Проверяет допустимость имени веб-файла.
 * @param name Имя файла, поля или сервера.
 * @return true при допустимом имени.
 */
bool WebInstall_FileName(const char *name);
/**
 * @brief Проверяет структуру и содержимое манифеста.
 * @param manifest Текст манифеста установки.
 * @param length Число обрабатываемых элементов или байтов.
 * @return true при корректном манифесте.
 */
bool WebInstall_ManifestValid(const char *manifest, size_t length);

/**
 * @brief Начинает установку по манифесту.
 * @param manifest Текст манифеста установки.
 * @param now Монотонная метка начала установки, мс.
 * @param session Идентификатор сеанса установки.
 * @return true при принятом запросе.
 */
bool WebInstall_Start(const char *manifest, uint32_t now, uint32_t *session);
/**
 * @brief Проверяет идентификатор сеанса установки.
 * @param session Идентификатор сеанса установки.
 * @return true при совпадении.
 */
bool WebInstall_Session(uint32_t session);
/**
 * @brief Сверяет файл с очередной записью манифеста.
 * @param name Имя файла, поля или сервера.
 * @param length Число обрабатываемых элементов или байтов.
 * @return true при совпадении.
 */
bool WebInstall_MatchFile(const char *name, uint32_t length);
/**
 * @brief Создаёт очередной файл во внешней Flash.
 * @return true при успешном создании.
 */
bool WebInstall_OpenFile(void);
/**
 * @brief Записывает очередной блок файла.
 * @param data Указатель на передаваемые данные.
 * @param count Число обрабатываемых элементов или байтов.
 * @return true при успешной записи.
 */
bool WebInstall_Write(const void *data, uint32_t count);
/**
 * @brief Завершает запись текущего файла.
 * @param now Монотонная метка времени, мс.
 * @return true при успешном завершении.
 */
bool WebInstall_EndFile(uint32_t now);
/**
 * @brief Подтверждает завершение установки и записывает маркер.
 * @return true при успешном завершении.
 */
bool WebInstall_Commit(void);
/**
 * @brief Прерывает текущую установку.
 */
void WebInstall_Abort(void);

extern const char WebInstall_PageHead[]; /**< Начальная часть HTML страницы установки. */
extern const char WebInstall_PageScript[]; /**< Сценарий страницы установки файлов. */

#endif
