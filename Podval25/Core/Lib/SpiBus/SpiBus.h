#ifndef PODVAL_SPI_BUS_H
#define PODVAL_SPI_BUS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { SPIDEV_W5500, SPIDEV_FLASH } SpiDev;

enum {
    SPIBUS_OK = 0,
    SPIBUS_OVERRUN = 1,
    SPIBUS_TIMEOUT = 2,
    SPIBUS_IO = 4,
    SPIBUS_DMA_MIN = 16,
    SPIBUS_DMA_TIMEOUT = 50
};

/* Call once after kernel initialization, before starting tasks.
 * Before the scheduler starts, transactions use polling. */
bool spiBusInit(void);

/* Task context only. A successful select must be paired with deselect.
 * Commands and data between them use the same CS assertion. */
bool spiBusSelect(SpiDev device);
void spiBusDeselect(SpiDev device);
uint8_t spiBusXfer(uint8_t byte, uint8_t *received);
uint8_t spiBusSend(const uint8_t *buffer, size_t count);
uint8_t spiBusRec(uint8_t *buffer, size_t count);

#ifdef __cplusplus
}
#endif

#endif
