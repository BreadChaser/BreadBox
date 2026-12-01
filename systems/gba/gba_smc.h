/* GPL-2.0-or-later. Cartridge-specific dynarec configuration. */
#ifndef BB_GBA_SMC_H
#define BB_GBA_SMC_H

#include <stdint.h>

void gba_smc_config(unsigned cpu_options, const unsigned char *header, uint32_t cartridge_crc);

#endif
