#ifndef PODVAL_SERIAL_FLASH_C_H
#define PODVAL_SERIAL_FLASH_C_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SF_OK = 0,
    SF_EXISTS = -1,
    SF_CORRUPT = -2,
    SF_FULL = -3,
    SF_NO_SPACE = -4,
    SF_IO = -5,
    SF_INVALID = -6,
    SF_NOT_FOUND = -7,
    SF_BLANK = -8
} SfStatus;

typedef struct {
    uint32_t address;
    uint32_t size;
} SfFile;

/* Use from one task, or serialize complete filesystem operations externally.
 * Handles must come from Sf_Open and expire when erase begins. */
bool Sf_Init(void);
uint32_t Sf_Capacity(void);
/* JEDEC ID uses 3 bytes, or 5 for Spansion. Unused bytes are zero. */
bool Sf_ReadId(uint8_t id[5]);

SfStatus Sf_FreeSpace(uint32_t *bytes);
/* Initialize to zero and add files in the order they will be created. */
typedef struct {
    uint16_t slots;
    uint32_t names;
    uint32_t end;
} SfLayout;
SfStatus Sf_PlanFile(SfLayout *layout, uint32_t nameBytes, uint32_t size);
SfStatus Sf_Create(const char *name, uint32_t size);
SfStatus Sf_Open(const char *name, SfFile *file);
/* Transfers exactly count bytes within a file. Write only to erased bytes.
 * An I/O error during programming may leave part of the range programmed. */
SfStatus Sf_Read(const SfFile *file, uint32_t offset, void *data, uint32_t count);
SfStatus Sf_Write(const SfFile *file, uint32_t offset, const void *data, uint32_t count);

void Sf_ListBegin(void);
SfStatus Sf_ListNext(char *name, uint32_t nameCapacity, uint32_t *fileSize);

/* Clear further bits in a previously written marker and verify separately. */
SfStatus Sf_ClearMarker(const SfFile *file);
/* Erase is asynchronous. Poll until done before creating the new files. */
bool Sf_EraseAll(void);
bool Sf_PollReady(bool *done);

#ifdef __cplusplus
}
#endif

#endif
