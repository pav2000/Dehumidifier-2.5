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

/** Описывает журнал диагностики и результаты самотестирования. */

#ifndef APP_DIAG_H
#define APP_DIAG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/** Коды результатов диагностики. */
typedef enum
{
    APP_DIAG_OK               =   0, /**< Ошибок нет. */
    APP_DIAG_INIT_FAIL        =  -1, /**< Ошибка инициализации. */
    APP_DIAG_RTOS_INIT        =  -2, /**< Ошибка инициализации RTOS. */
    APP_DIAG_RTOS_TASK        =  -3, /**< Ошибка создания задачи. */
    APP_DIAG_CTRL_QUEUE       =  -4, /**< Ошибка очереди управления. */
    APP_DIAG_CFG_INVALID      =  -5, /**< Недействительные настройки. */
    APP_DIAG_CFG_SAVE         =  -6, /**< Ошибка сохранения настроек. */
    APP_DIAG_SPI_INIT         =  -7, /**< Ошибка инициализации SPI. */
    APP_DIAG_SPI_IO           =  -8, /**< Ошибка обмена SPI. */
    APP_DIAG_W5500_PROBE      =  -9, /**< W5500 не отвечает. */
    APP_DIAG_W5500_INIT       = -10, /**< Ошибка настройки W5500. */
    APP_DIAG_DHCP_FAILED      = -11, /**< Отказ DHCP. */
    APP_DIAG_DHCP_TIMEOUT     = -12, /**< Таймаут DHCP. */
    APP_DIAG_NET_SOCKET       = -13, /**< Ошибка сетевого сокета. */
    APP_DIAG_NET_TX           = -14, /**< Ошибка сетевой передачи. */
    APP_DIAG_SF_INIT          = -15, /**< Ошибка запуска внешней Flash. */
    APP_DIAG_SF_CORRUPT       = -16, /**< Повреждены данные внешней Flash. */
    APP_DIAG_SF_ERASE         = -17, /**< Ошибка стирания внешней Flash. */
    APP_DIAG_SF_CREATE        = -18, /**< Ошибка создания файла. */
    APP_DIAG_SF_READ          = -19, /**< Ошибка чтения файла. */
    APP_DIAG_SF_WRITE         = -20, /**< Ошибка записи файла. */
    APP_DIAG_WEB_INCOMPLETE   = -21, /**< Веб-файлы установлены не полностью. */
    APP_DIAG_INSTALL_MANIFEST = -22, /**< Недействительный манифест. */
    APP_DIAG_INSTALL_FILE     = -23, /**< Ошибка файла установки. */
    APP_DIAG_INSTALL_ABORT    = -24, /**< Установка прервана. */
    APP_DIAG_DHT_SIGNAL       = -25, /**< Ошибка сигнала DHT22. */
    APP_DIAG_DHT_CRC          = -26, /**< Ошибка контрольной суммы DHT22. */
    APP_DIAG_DHT_DATA         = -27, /**< Недействительные данные DHT22. */
    APP_DIAG_NTP_TIMEOUT      = -28, /**< Таймаут NTP. */
    APP_DIAG_RTC_IO           = -29, /**< Ошибка обмена с RTC. */
    APP_DIAG_LINK_DOWN        = -30, /**< Нет физической сетевой связи. */
    APP_DIAG_NET_IP_INVALID   = -31, /**< Недействительный IP-адрес. */
    APP_DIAG_NTP_REPLY        = -32, /**< Недействительный ответ NTP. */
    APP_DIAG_DNS_FAIL         = -33, /**< Ошибка разрешения имени DNS. */
    APP_DIAG_RTC_UNSET        = -34, /**< Время RTC не установлено. */
    APP_DIAG_NTP_CONFIG_CHANGED = -35, /**< Параметры NTP изменились. */
    APP_DIAG_ADC_HW_CALIBRATION = -36, /**< Ошибка аппаратной калибровки АЦП. */
    APP_DIAG_SELFTEST_DHT_IN = -37, /**< Самотест внутреннего DHT22. */
    APP_DIAG_SELFTEST_DHT_OUT = -38, /**< Самотест наружного DHT22. */
    APP_DIAG_SELFTEST_DHT_BOTH = -39, /**< Самотест обоих DHT22. */
    APP_DIAG_ADC_RAIL = -40, /**< Сигнал датчика тока у границы АЦП. */
    APP_DIAG_ADC_SPREAD = -41, /**< Большой разброс нулевого сигнала. */
    APP_DIAG_RTC_STOPPED = -42, /**< Секунды RTC не изменились. */
    APP_DIAG_RTC_STEP = -43 /**< Неожиданный ход RTC. */
} AppDiagCode;

/** Идентификаторы событий журнала. */
typedef enum
{
    APP_DIAG_EVENT_BOOT = 1, /**< Загрузка. */
    APP_DIAG_EVENT_RESET, /**< Причина сброса. */
    APP_DIAG_EVENT_MCU_INIT, /**< Запуск контроллера. */
    APP_DIAG_EVENT_CONFIG, /**< Настройки. */
    APP_DIAG_EVENT_FAN_INITIAL, /**< Исходное состояние вентилятора. */
    APP_DIAG_EVENT_TFT_INIT_SENT, /**< Инициализация дисплея. */
    APP_DIAG_EVENT_RTOS, /**< Запуск RTOS. */
    APP_DIAG_EVENT_SPI_INIT, /**< Инициализация SPI. */
    APP_DIAG_EVENT_CONTROL_QUEUE, /**< Очередь управления. */
    APP_DIAG_EVENT_TASK_CREATED, /**< Создание задачи. */
    APP_DIAG_EVENT_TASK_STARTED, /**< Запуск задачи. */
    APP_DIAG_EVENT_ADC_CALIBRATION, /**< Калибровка АЦП. */
    APP_DIAG_EVENT_DHT_IN, /**< Внутренний DHT22. */
    APP_DIAG_EVENT_DHT_OUT, /**< Наружный DHT22. */
    APP_DIAG_EVENT_RTC_READ, /**< Чтение RTC. */
    APP_DIAG_EVENT_FLASH_CAPACITY, /**< Ёмкость Flash. */
    APP_DIAG_EVENT_FLASH_JEDEC, /**< Идентификатор Flash. */
    APP_DIAG_EVENT_WEB_CHECK, /**< Проверка веб-файлов. */
    APP_DIAG_EVENT_W5500_PROBE, /**< Проверка W5500. */
    APP_DIAG_EVENT_W5500_INIT, /**< Настройка W5500. */
    APP_DIAG_EVENT_NET_MODE, /**< Режим сети. */
    APP_DIAG_EVENT_NET_LINK, /**< Состояние связи. */
    APP_DIAG_EVENT_NET_DHCP, /**< DHCP. */
    APP_DIAG_EVENT_NET_SOURCE, /**< Источник адреса. */
    APP_DIAG_EVENT_NET_MAC_HIGH, /**< Старшая часть MAC. */
    APP_DIAG_EVENT_NET_MAC_LOW, /**< Младшая часть MAC. */
    APP_DIAG_EVENT_NET_IP, /**< IP-адрес. */
    APP_DIAG_EVENT_NET_MASK, /**< Маска сети. */
    APP_DIAG_EVENT_NET_GATEWAY, /**< Шлюз. */
    APP_DIAG_EVENT_NET_DNS, /**< DNS. */
    APP_DIAG_EVENT_NET_HTTP_PORT, /**< Порт HTTP. */
    APP_DIAG_EVENT_NET_NTP, /**< Синхронизация NTP. */
    APP_DIAG_EVENT_HTTP_OPEN, /**< Открытие HTTP-сокета. */
    APP_DIAG_EVENT_HTTP_LISTEN, /**< Прослушивание HTTP. */
    APP_DIAG_EVENT_REPEATS, /**< Повторы события. */
    APP_DIAG_EVENT_FAN_COMMAND, /**< Команда вентилятора. */
    APP_DIAG_EVENT_SPI_POLL, /**< Опросный обмен SPI. */
    APP_DIAG_EVENT_SPI_DMA, /**< Обмен SPI через DMA. */
    APP_DIAG_EVENT_SPI_SELECT, /**< Выбор устройства SPI. */
    APP_DIAG_EVENT_CONFIG_SAVE, /**< Сохранение настроек. */
    APP_DIAG_EVENT_HTTP_TX, /**< Передача HTTP. */
    APP_DIAG_EVENT_WEB_READ, /**< Чтение веб-файла. */
    APP_DIAG_EVENT_INSTALL_START, /**< Начало установки. */
    APP_DIAG_EVENT_INSTALL_ERASE, /**< Стирание при установке. */
    APP_DIAG_EVENT_INSTALL_RESULT, /**< Результат установки. */
    APP_DIAG_EVENT_INSTALL_REQUEST, /**< Запрос установки. */
    APP_DIAG_EVENT_NTP_RESULT, /**< Результат NTP. */
    APP_DIAG_EVENT_WEB_METADATA, /**< Метаданные веб-файлов. */
    APP_DIAG_EVENT_SELFTEST_START, /**< Начало самотеста. */
    APP_DIAG_EVENT_SELFTEST_STAGE, /**< Этап самотеста. */
    APP_DIAG_EVENT_SELFTEST_END, /**< Завершение самотеста. */
    APP_DIAG_EVENT_SCREEN_MAIN, /**< Основной экран. */
    APP_DIAG_EVENT_DNS_RESULT, /**< Результат DNS. */
    APP_DIAG_EVENT_HEAP_FREE, /**< Свободная память. */
    APP_DIAG_EVENT_STACK_MIN_FREE, /**< Минимальный остаток стека. */
    APP_DIAG_EVENT_STACK_OVERFLOW, /**< Переполнение стека. */
    APP_DIAG_EVENT_ADC_ZERO, /**< Смещение и разброс нулевого сигнала. */
    APP_DIAG_EVENT_RTC_PROGRESS /**< Ход RTC за измеренный интервал. */
} AppDiagEvent;

/** Биты причин сброса. */
enum
{
    APP_DIAG_RESET_PIN = 1U << 0, /**< Сброс по выводу NRST. */ APP_DIAG_RESET_POWER = 1U << 1, /**< Сброс при подаче питания. */
    APP_DIAG_RESET_SOFTWARE = 1U << 2, /**< Программный сброс. */ APP_DIAG_RESET_IWDG = 1U << 3, /**< Сброс независимым watchdog. */
    APP_DIAG_RESET_WWDG = 1U << 4, /**< Сброс оконным watchdog. */ APP_DIAG_RESET_LOW_POWER = 1U << 5 /**< Сброс при выходе из энергосбережения. */
};

/**
 * @brief Читает и сбрасывает признак переполнения стека.
 * @return true, если переполнение зарегистрировано.
 */
bool AppDiag_TakeStackOverflow(void);

/** Источник сетевого адреса. */
enum { APP_DIAG_NET_STATIC = 0, /**< Статический сетевой адрес. */ APP_DIAG_NET_DHCP = 1 /**< Адрес получен по DHCP. */ };
/** Состояние веб-хранилища. */
enum { APP_DIAG_WEB_EMPTY = 0, /**< Веб-файлы отсутствуют. */ APP_DIAG_WEB_READY = 1 /**< Веб-файлы установлены. */ };
/** Идентификаторы задач. */
enum { APP_DIAG_TASK_SENSOR = 1, /**< Задача управления датчиками. */ APP_DIAG_TASK_TFT, /**< Задача дисплея. */ APP_DIAG_TASK_WEB /**< Задача сетевых служб. */ };
/** Этапы запуска контроллера. */
enum
{
    APP_DIAG_MCU_HAL = 1, /**< Инициализация HAL. */ APP_DIAG_MCU_CLOCK, /**< Настройка тактирования. */ APP_DIAG_MCU_ADC, /**< Настройка АЦП. */
    APP_DIAG_MCU_IWDG, /**< Настройка watchdog. */ APP_DIAG_MCU_RTC, /**< Настройка RTC. */ APP_DIAG_MCU_UART, /**< Настройка UART. */
    APP_DIAG_MCU_SPI1, /**< Настройка SPI1. */ APP_DIAG_MCU_SPI2, /**< Настройка SPI2. */ APP_DIAG_MCU_DONE /**< Инициализация завершена. */
};
/** Этапы запуска RTOS. */
enum { APP_DIAG_RTOS_KERNEL_INIT = 1, /**< Инициализация ядра RTOS. */ APP_DIAG_RTOS_KERNEL_START /**< Запуск ядра RTOS. */ };
/** Ёмкость журнала. */
enum { APP_DIAG_CAPACITY = 256 /**< Ёмкость журнала, записей. */ };

/** Запись диагностического журнала. */
typedef struct
{
    int16_t code; /**< Диагностический код события. */
    uint16_t event; /**< Идентификатор диагностического события. */
    uint32_t parameter; /**< Дополнительные данные события. */
} AppDiagRecord;

/** Состояние наблюдения за повторяющимся событием. */
typedef struct
{
    uint32_t parameter; /**< Последние дополнительные данные события. */
    int16_t code; /**< Последний наблюдавшийся код. */
    uint16_t repeats; /**< Число повторов результата. */
    bool seen; /**< Признак первого наблюдения. */
} AppDiagObservation;

/**
 * @brief Добавляет событие в кольцевой журнал.
 * @param event Идентификатор диагностического события.
 * @param code Диагностический код результата.
 * @param parameter Дополнительные данные диагностического события.
 */
void AppDiag_Write(uint16_t event, AppDiagCode code, uint32_t parameter);

/**
 * @brief Записывает первое событие, смену результата и повторы ошибок.
 * @param state Состояние операции или наблюдения.
 * @param event Идентификатор диагностического события.
 * @param code Диагностический код результата.
 * @param parameter Дополнительные данные диагностического события.
 */
void AppDiag_Observe(AppDiagObservation *state, uint16_t event,
                     AppDiagCode code, uint32_t parameter);
/**
 * @brief Читает последнюю зарегистрированную ошибку.
 * @return Запись последней ошибки.
 */
AppDiagRecord AppDiag_LastError(void);
/**
 * @brief Читает последнюю запись журнала.
 * @param record Выход для диагностической записи.
 * @return true при наличии записи.
 */
bool AppDiag_ReadLatest(AppDiagRecord *record);
/**
 * @brief Определяет число видимых записей.
 * @return Количество записей.
 */
uint16_t AppDiag_Count(void);

/**
 * @brief Читает запись по индексу от старой к новой.
 * @param index Индекс запрашиваемого элемента.
 * @param record Выход для диагностической записи.
 * @return true при успешном чтении.
 */
bool AppDiag_Read(uint16_t index, AppDiagRecord *record);

/** Позиции ограниченного обхода журнала. */
typedef struct
{
    uint32_t position; /**< Позиция следующего чтения. */
    uint32_t end; /**< Конечная позиция снимка. */
} AppDiagReader;

/**
 * @brief Фиксирует границы чтения журнала.
 * @return Состояние обхода журнала.
 */
AppDiagReader AppDiag_BeginRead(void);
/**
 * @brief Читает следующую запись в зафиксированных границах.
 * @param reader Состояние обхода журнала.
 * @param record Выход для диагностической записи.
 * @return true при успешном чтении.
 */
bool AppDiag_ReadNext(AppDiagReader *reader, AppDiagRecord *record);

/**
 * @brief Форматирует запись журнала с переводом строки.
 * @param record Указатель на диагностическую запись.
 * @param out Буфер результата.
 * @param capacity Размер буфера в байтах.
 * @return Длина результата в байтах.
 */
size_t AppDiag_Format(const AppDiagRecord *record, char *out, size_t capacity);

/**
 * @brief Очищает видимый журнал, сохраняя последнюю ошибку.
 */
void AppDiag_Clear(void);

/** Этапы самотестирования. */
typedef enum
{
    APP_SELFTEST_MCU, /**< Проверка контроллера. */
    APP_SELFTEST_STORAGE, /**< Проверка хранилища. */
    APP_SELFTEST_SENSORS, /**< Проверка датчиков. */
    APP_SELFTEST_CURRENT, /**< Проверка датчика тока. */
    APP_SELFTEST_ETHERNET, /**< Проверка Ethernet. */
    APP_SELFTEST_IP, /**< Проверка сетевого адреса. */
    APP_SELFTEST_CLOCK, /**< Проверка хода RTC. */
    APP_SELFTEST_NTP, /**< Проверка синхронизации NTP. */
    APP_SELFTEST_TASKS, /**< Проверка задач. */
    APP_SELFTEST_COUNT /**< Число этапов проверки. */
} AppSelfTestStage;

/** Состояния этапа самотестирования. */
typedef enum
{
    APP_SELFTEST_PENDING, /**< Ожидание проверки. */
    APP_SELFTEST_RUNNING, /**< Проверка выполняется. */
    APP_SELFTEST_OK, /**< Проверка успешна. */
    APP_SELFTEST_ERROR, /**< Проверка завершилась ошибкой. */
    APP_SELFTEST_SKIPPED, /**< Проверка пропущена. */
    APP_SELFTEST_WARNING /**< Проверка завершилась предупреждением. */
} AppSelfTestStatus;

/** Результат этапа самотестирования. */
typedef struct
{
    AppSelfTestStatus status; /**< Состояние этапа проверки. */
    AppDiagCode code; /**< Диагностический код результата. */
} AppSelfTestResult;

/** Снимок результатов всех этапов. */
typedef struct
{
    AppSelfTestResult stages[APP_SELFTEST_COUNT]; /**< Результаты по индексам этапов самотеста. */
} AppSelfTestSnapshot;

/**
 * @brief Обновляет результат этапа самотестирования.
 * @param stage Идентификатор этапа операции.
 * @param status Новое состояние этапа.
 * @param code Диагностический код результата.
 * @return true, если состояние принято.
 */
bool AppSelfTest_Update(AppSelfTestStage stage, AppSelfTestStatus status, AppDiagCode code);

/**
 * @brief Копирует согласованный снимок самотеста.
 * @param snapshot Выход для результатов самотеста.
 */
void AppSelfTest_Read(AppSelfTestSnapshot *snapshot);

#endif
