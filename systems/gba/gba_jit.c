#include "bb_system.h"
#if BB_GBA_TRIAL_RAM_GROW
#include "bb_arena.h"
#include "cold_code.h"
#endif
#include "../../gba-core/gpsp_config.h"

extern const bb_system_t bb_system_gba;
extern unsigned gpsp_gba_ram_cache_capacity;

#if BB_GBA_TRIAL_RAM_GROW
static bool ram_growth_available __attribute__((section(".gba_ram_trial.bss")));

BB_MENU_CODE bool bb_gba_jit_can_grow(void)
{
    return ram_growth_available && bb_exec_held();
}
#endif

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
#if BB_GBA_TRIAL_RAM_GROW
    ram_growth_available = false;
#endif
    if (!base || rom_size > bytes || ram_size > bytes - rom_size)
        return false;

#if BB_GBA_TRIAL_RAM_GROW
    ram_growth_available = bytes - rom_size >=
        RAM_TRANSLATION_CACHE_LARGE_SIZE + (size_t)GBA_RAM_RANGE_STORAGE_BYTES;
#endif
    *rom = base;
    *ram = base + rom_size;
    return true;
}
