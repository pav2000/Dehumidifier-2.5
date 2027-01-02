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

/** Определяет внутренние данные HTTP-запросов и общий рабочий буфер. */

#ifndef HTTP_INTERNAL_H
#define HTTP_INTERNAL_H

#include "app_config.h"
#include "web_install.h"

/** Размер рабочего буфера HTTP. */
enum { HTTP_BUFFER_SIZE = 1792 /**< Размер рабочего буфера HTTP, байт. */ };
#define HTTP_UPLOAD_CHUNK (HTTP_BUFFER_SIZE - WEB_INSTALL_MANIFEST_LIMIT)
/** Общая рабочая область HTTP. */
typedef struct
{
    char text[HTTP_BUFFER_SIZE]; /**< Рабочая область для текста HTTP. */
} HttpWorkspace;

/** Разобранный HTTP-запрос. */
typedef struct {
    char *path; /**< Путь HTTP-запроса. */
    char ifNoneMatch[32]; /**< Одиночный ETag из запроса или маска *. */
    bool post; /**< Признак метода POST. */
    bool hasLength; /**< Признак заголовка длины тела. */
    bool hasInstallHeader; /**< Признак заголовка установки. */
    bool settingsContent; /**< Признак содержимого формы настроек. */
    bool diagClearContent; /**< Признак содержимого запроса очистки журнала. */
    bool begin; /**< Признак начала установки. */
    uint32_t length; /**< Длина тела запроса, байт. */
    uint32_t session; /**< Идентификатор сеанса установки. */
} HttpRequest;

extern HttpWorkspace httpWorkspace; /**< Общий буфер HTTP-запросов и истории. */

/**
 * @brief Инициализирует состояние HTTP-сервера.
 */
void Http_Init(void);
/**
 * @brief Обслуживает два HTTP-сокета и продвигает отдачу файлов.
 * @param uptimeSeconds Время работы устройства, с.
 * @return true, если есть активная передача файла.
 */
bool Http_Poll(uint32_t uptimeSeconds);
/**
 * @brief Отправляет JSON с замерами последней передачи файла после заголовков ответа.
 * @param sock Номер сокета W5500.
 */
void Http_FileTimingReport(uint8_t sock);
/** Запускает передачу 1 МиБ из рабочего буфера для замера сети. */
void Http_StartThroughput(uint8_t sock);
/**
 * @brief Предоставляет буфер загрузки файлов.
 * @return Указатель на рабочий буфер.
 */
char *Http_UploadScratch(void);

/* Выводит ответ из неизменяемых данных. При заполнении TX функция render
 * вызывается снова после SENDOK. Уже отправленный префикс пропускается. */
void Http_Stream(uint8_t sock, void (*render)(uint8_t));
void Http_AbortStream(void);
bool Http_PinHistory(uint8_t sock);

/**
 * @brief Добавляет данные в текущую порцию TX.
 * @param sock Номер аппаратного сокета W5500.
 * @param data Данные для передачи.
 * @param length Размер данных, байт.
 * @return true, если весь фрагмент учтён в ответе.
 */
bool Http_Send(uint8_t sock, const void *data, uint16_t length);
/**
 * @brief Передаёт строку клиенту.
 * @param sock Номер аппаратного сокета W5500.
 * @param text Строка для обработки или передачи.
 */
void Http_Print(uint8_t sock, const char *text);
/**
 * @brief Передаёт строку с переводом строки.
 * @param sock Номер аппаратного сокета W5500.
 * @param text Строка для обработки или передачи.
 */
void Http_Println(uint8_t sock, const char *text);
/**
 * @brief Отправляет текстовый HTTP-ответ.
 * @param sock Номер аппаратного сокета W5500.
 * @param status Строка статуса HTTP.
 * @param message Текст ответа.
 */
void Http_Text(uint8_t sock, const char *status, const char *message);
/**
 * @brief Читает полностью полученное тело запроса.
 * @param sock Номер аппаратного сокета W5500.
 * @param data Буфер для тела запроса.
 * @param count Число байтов для чтения.
 * @param started Монотонная метка времени, мс.
 * @return true при полном чтении.
 */
bool Http_ReadBody(uint8_t sock, void *data, uint16_t count);

/**
 * @brief Направляет запрос к обработчику API.
 * @param sock Номер аппаратного сокета W5500.
 * @param request Данные HTTP-запроса.
 * @param uptimeSeconds Время работы устройства, с.
 */
void Http_ApiDispatch(uint8_t sock, const HttpRequest *request, uint32_t uptimeSeconds);
/**
 * @brief Отправляет встроенную страницу состояния и настроек.
 * @param sock Номер аппаратного сокета W5500.
 */
void Http_LegacyPage(uint8_t sock);
/**
 * @brief Разбирает и проверяет параметры формы.
 * @param form Данные HTTP-запроса.
 * @param strict Признак строгой проверки формата.
 * @return Имя ошибочного поля или NULL.
 */
const char *Http_ParseSettings(char *form, bool strict);

#endif
