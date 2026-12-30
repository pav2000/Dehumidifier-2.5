#include "serial_flash_c.h"
#include "SerialFlash.h"
#include <string.h>

bool Sf_Init(void)
{
    return SerialFlash.begin();
}

uint32_t Sf_Capacity(void)
{
    return SerialFlash.Capacity;
}

bool Sf_ReadId(uint8_t id[5])
{
    if (!id) return false;
    memset(id, 0, 5);
    return SerialFlash.readID(id);
}

SfStatus Sf_FreeSpace(uint32_t *bytes)
{
    if (!bytes) return SF_INVALID;
    if (!Sf_Capacity()) {
        *bytes = 0;
        return SF_IO;
    }
    SerialFlashStatus status;
    *bytes = SerialFlash.free_size(&status, false);
    return static_cast<SfStatus>(status);
}

SfStatus Sf_PlanFile(SfLayout *layout, uint32_t nameBytes, uint32_t size)
{
    if (!layout || !nameBytes) return SF_INVALID;
    if (!Sf_Capacity()) return SF_IO;
    return static_cast<SfStatus>(SerialFlash.planFile(layout->slots, layout->names,
                                                     layout->end, nameBytes, size));
}

SfStatus Sf_Create(const char *name, uint32_t size)
{
    if (!Sf_Capacity()) return SF_IO;
    return static_cast<SfStatus>(SerialFlash.create(name, size));
}

SfStatus Sf_Open(const char *name, SfFile *file)
{
    if (!file) return SF_INVALID;
    *file = {};
    if (!Sf_Capacity()) return SF_IO;
    SerialFlashStatus status;
    SerialFlashFile found = SerialFlash.open(name, &status);
    if (found) {
        file->address = found.getFlashAddress();
        file->size = found.size();
    }
    return static_cast<SfStatus>(status);
}

static bool validRange(const SfFile *file, uint32_t offset, const void *data, uint32_t count)
{
    const uint32_t capacity = Sf_Capacity();
    return file && file->address && file->address <= capacity &&
           file->size <= capacity - file->address && offset <= file->size &&
           count <= file->size - offset && (data || count == 0);
}

SfStatus Sf_Read(const SfFile *file, uint32_t offset, void *data, uint32_t count)
{
    if (!validRange(file, offset, data, count)) return SF_INVALID;
    return SerialFlash.read(file->address + offset, data, count) ? SF_OK : SF_IO;
}

SfStatus Sf_Write(const SfFile *file, uint32_t offset, const void *data, uint32_t count)
{
    if (!validRange(file, offset, data, count)) return SF_INVALID;
    return SerialFlash.write(file->address + offset, data, count) ? SF_OK : SF_IO;
}

void Sf_ListBegin(void)
{
    SerialFlash.opendir();
}

SfStatus Sf_ListNext(char *name, uint32_t nameCapacity, uint32_t *fileSize)
{
    if (!fileSize) return SF_INVALID;
    if (!Sf_Capacity()) return SF_IO;
    SerialFlashStatus status;
    SerialFlash.readdir(name, nameCapacity, *fileSize, &status);
    return static_cast<SfStatus>(status);
}

SfStatus Sf_ClearMarker(const SfFile *file)
{
    const uint32_t cleared = 0;
    if (!file || file->size != sizeof(cleared)) return SF_INVALID;
    return Sf_Write(file, 0, &cleared, sizeof(cleared));
}

bool Sf_EraseAll(void)
{
    return SerialFlash.eraseAll();
}

bool Sf_PollReady(bool *done)
{
    if (!done) return false;
    *done = false;
    return Sf_Capacity() && SerialFlash.pollReady(*done);
}
