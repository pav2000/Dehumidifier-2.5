/*
 * dht22.h
 *
 * Этап 4 плана переноса: порт SimpleDHT22 (DHT.h/DHT.ino, winlin, MIT) с
 * Arduino/STM32duino на чистый C + STM32 HAL. Библиотеки под DHT22 в
 * проекте не было — этот модуль написан заново по мотивам оригинала,
 * фронты измеряются аппаратным захватом TIM4 и сохраняются через DMA1.
 *
 * Отличия от оригинала:
 *  - стартовый импульс и таймаут кадра измеряются через DWT
 *  - переключение режима линии выполняется через HAL_GPIO_Init/WritePin
 *  - класс SimpleDHT/SimpleDHT22 -> DHT22_Handle + функции
 *  - SimpleDHT11 не портировался (в проекте используется только DHT22)
 */
#ifndef DHT22_H
#define DHT22_H

#include <stdint.h>
#include "main.h"

#ifdef __cplusplus
extern "C" {
#endif

#define DHT22_ErrSuccess        0
#define DHT22_ErrStartLow       0x10  /* не дождались низкого уровня старта */
#define DHT22_ErrStartHigh      0x11  /* не дождались высокого уровня старта */
#define DHT22_ErrDataLow        0x12  /* не дождались низкого уровня бита данных */
#define DHT22_ErrDataRead       0x13  /* не дождались высокого уровня бита данных */
#define DHT22_ErrDataEOF        0x14  /* не дождались завершающего низкого уровня */
#define DHT22_ErrDataChecksum   0x15  /* не сошлась контрольная сумма */
#define DHT22_ErrZeroSamples    0x16  /* температура и влажность обе 0 (сорванные данные) */
#define DHT22_ErrRange          0x17  /* показания вне диапазона датчика */

typedef struct
{
    GPIO_TypeDef *port;
    uint16_t      pin;
} DHT22_Handle;

/* Поддерживаемые выводы: PB6 (TIM4 TI1) и PB7 (TIM4 TI2).
 * Измерения выполняются последовательно через общие TIM4 и DMA1 CH1/CH4. */
void DHT22_Init(DHT22_Handle *h, GPIO_TypeDef *port, uint16_t pin);

/* Прочитать температуру (°C) и влажность (%RH), как SimpleDHT22::read2().
 * Возвращает DHT22_ErrSuccess (0) при успехе, иначе один из DHT22_Err*. */
int DHT22_Read(DHT22_Handle *h, float *temperature, float *humidity);

#ifdef __cplusplus
}
#endif

#endif /* DHT22_H */
