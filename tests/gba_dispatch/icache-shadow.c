/* Guest side of the instruction-cache replay. CPU writes stay private until a sync. */
#include "icache-shadow.h"

#include <assert.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

void bb_verify_icache_publish(uintptr_t rom_address, const void *rom, size_t rom_size,
                             uintptr_t ram_address, const void *ram, size_t ram_size)
{
    static struct icache_shadow *shadow;
    if (!shadow) {
        const char *filename = getenv("BB_ICACHE_SHADOW");
        if (!filename)
            return;
        int file = open(filename, O_RDWR);
        assert(file >= 0);
        shadow = mmap(NULL, sizeof(*shadow), PROT_READ | PROT_WRITE, MAP_SHARED, file, 0);
        assert(shadow != MAP_FAILED);
        close(file);
    }

    assert(rom_size <= sizeof(shadow->rom) && ram_size <= sizeof(shadow->ram));
    memcpy(shadow->rom, rom, rom_size);
    if (!getenv("BB_ICACHE_STALE_RAM"))
        memcpy(shadow->ram, ram, ram_size);
    shadow->rom_address = rom_address;
    shadow->ram_address = ram_address;
    shadow->rom_size = rom_size;
    shadow->ram_size = ram_size;
}
