#include "bb_system.h"
#include "../../gba-core/gpsp_config.h"

extern const bb_system_t bb_system_gba;
extern unsigned gpsp_gba_ram_cache_capacity;

/* The session owns the executable loan and its protection. */
bool bb_gba_jit(void **rom, void **ram, size_t rom_size, size_t ram_size)
{
    if (!gpsp_gba_ram_cache_capacity)
        gpsp_gba_ram_cache_capacity = RAM_TRANSLATION_CACHE_SMALL_SIZE;
    const size_t ram_loan = gpsp_gba_ram_cache_capacity + (size_t)GBA_RAM_RANGE_STORAGE_BYTES;
    if (ram_size < ram_loan)
        ram_size = ram_loan;

    size_t bytes = 0;
    unsigned char *base = bb_session_system() == &bb_system_gba ? bb_exec_arena(&bytes) : NULL;
    *rom = *ram = NULL;
    if (!base || rom_size > bytes || ram_size > bytes - rom_size)
        return false;

    *rom = base;
    *ram = base + rom_size;
    return true;
}
