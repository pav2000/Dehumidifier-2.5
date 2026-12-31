#include "SpiBus.h"
#include "main.h"
#include "cmsis_os2.h"
#include "FreeRTOS.h"
#include "semphr.h"
#include <string.h>

extern SPI_HandleTypeDef hspi1;

static StaticSemaphore_t mutexStorage, completionStorage;
static SemaphoreHandle_t mutex, completion;
static bool selected, locked;
static SpiDev owner;
static uint8_t transactionStatus;
static uint8_t tx[512], rx[512]; /**< Пустые байты при чтении и приём встречных байтов при записи по SPI. */
static volatile bool dmaPending;
static volatile uint8_t dmaStatus;

bool spiBusInit(void)
{
    mutex = xSemaphoreCreateMutexStatic(&mutexStorage);
    completion = xSemaphoreCreateBinaryStatic(&completionStorage);
    return mutex && completion;
}

static void chipSelect(SpiDev device, GPIO_PinState state)
{
    if (device == SPIDEV_FLASH)
        HAL_GPIO_WritePin(W25Q_CS_GPIO_Port, W25Q_CS_Pin, state);
    else
        HAL_GPIO_WritePin(W5500_CS_GPIO_Port, W5500_CS_Pin, state);
}

bool spiBusSelect(SpiDev device)
{
    if (device != SPIDEV_FLASH && device != SPIDEV_W5500) return false;

    bool running = osKernelGetState() == osKernelRunning;
    if (running) {
        if (!mutex || xSemaphoreTake(mutex, portMAX_DELAY) != pdTRUE) return false;
    } else if (selected) {
        return false;
    }

    locked = running;
    owner = device;
    transactionStatus = SPIBUS_OK;
    selected = true;
    chipSelect(device, GPIO_PIN_RESET);
    return true;
}

void spiBusDeselect(SpiDev device)
{
    if (!selected || device != owner) return;
    chipSelect(device, GPIO_PIN_SET);
    selected = false;
    if (locked) (void)xSemaphoreGive(mutex);
}

static uint8_t fail(uint8_t status)
{
    dmaPending = false;
    (void)HAL_SPI_Abort(&hspi1);
    chipSelect(owner, GPIO_PIN_SET);
    /* Keep ownership until the caller closes the failed transaction. */
    transactionStatus = status;
    return status;
}

static uint8_t transfer(uint8_t *out, uint8_t *in, uint16_t count)
{
    HAL_StatusTypeDef status;
    if (!locked || count < SPIBUS_DMA_MIN) {
        status = HAL_SPI_TransmitReceive(&hspi1, out, in, count, SPIBUS_DMA_TIMEOUT);
    } else {
        (void)xSemaphoreTake(completion, 0);
        dmaPending = true;
        status = HAL_SPI_TransmitReceive_DMA(&hspi1, out, in, count);
        if (status == HAL_OK) {
            if (xSemaphoreTake(completion, pdMS_TO_TICKS(SPIBUS_DMA_TIMEOUT)) != pdTRUE)
                return fail(SPIBUS_TIMEOUT);
            return dmaStatus == SPIBUS_OK ? SPIBUS_OK : fail(dmaStatus);
        }
    }
    if (status == HAL_OK) return SPIBUS_OK;
    return fail(status == HAL_TIMEOUT ? SPIBUS_TIMEOUT : SPIBUS_IO);
}

static void completeDma(SPI_HandleTypeDef *spi, uint8_t status)
{
    if (spi != &hspi1 || !dmaPending) return;

    BaseType_t wake = pdFALSE;
    dmaPending = false;
    dmaStatus = status;
    (void)xSemaphoreGiveFromISR(completion, &wake);
    portYIELD_FROM_ISR(wake);
}

void HAL_SPI_TxRxCpltCallback(SPI_HandleTypeDef *spi)
{
    completeDma(spi, SPIBUS_OK);
}

void HAL_SPI_ErrorCallback(SPI_HandleTypeDef *spi)
{
    completeDma(spi, (HAL_SPI_GetError(spi) & HAL_SPI_ERROR_OVR) ? SPIBUS_OVERRUN : SPIBUS_IO);
}

uint8_t spiBusXfer(uint8_t byte, uint8_t *received)
{
    if (!selected) return SPIBUS_IO;
    if (transactionStatus != SPIBUS_OK) return transactionStatus;
    uint8_t data;
    uint8_t status = transfer(&byte, &data, 1);
    if (status == SPIBUS_OK && received) *received = data;
    return status;
}

static uint8_t transferBlocks(const uint8_t *source, uint8_t *destination, size_t count)
{
    if (!selected) return SPIBUS_IO;
    if (transactionStatus != SPIBUS_OK) return transactionStatus;

    while (count) {
        const uint16_t length = count > sizeof(tx) ? sizeof(tx) : (uint16_t)count;
        /* Для встречного направления SPI нужен служебный буфер DMA. */
        if (!source) memset(tx, 0xff, length);
        uint8_t status = transfer(source ? (uint8_t *)source : tx,
                                  destination ? destination : rx, length);
        if (status != SPIBUS_OK) return status;

        if (source) source += length;
        if (destination) destination += length;
        count -= length;
    }
    return SPIBUS_OK;
}

uint8_t spiBusSend(const uint8_t *buffer, size_t count)
{
    return count && !buffer ? SPIBUS_IO : transferBlocks(buffer, NULL, count);
}

uint8_t spiBusRec(uint8_t *buffer, size_t count)
{
    return count && !buffer ? SPIBUS_IO : transferBlocks(NULL, buffer, count);
}
