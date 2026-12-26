/* Test-only view of the last two ARM JIT arenas published by the guest. */
#ifndef BB_TEST_ICACHE_SHADOW_H
#define BB_TEST_ICACHE_SHADOW_H

#include <stdint.h>

#define ICACHE_SHADOW_ROM (10 * 1024 * 1024)
#define ICACHE_SHADOW_RAM (1024 * 1024)

struct icache_shadow {
    uint32_t rom_address, ram_address, rom_size, ram_size;
    unsigned char rom[ICACHE_SHADOW_ROM];
    unsigned char ram[ICACHE_SHADOW_RAM];
};

#endif
