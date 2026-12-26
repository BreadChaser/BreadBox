/* GPL-2.0-or-later. Cartridge-specific dynarec configuration. */
#ifndef BB_GBA_SMC_H
#define BB_GBA_SMC_H

#include <stdint.h>

void gba_smc_config(unsigned cpu_options, const unsigned char *header, uint32_t cartridge_crc);
#if BB_GBA_TRIAL_GOLF || BB_GBA_TRIAL_MIXER || BB_GBA_TRIAL_RAM_GROW
void gba_smc_config_trial(unsigned cpu_options, const unsigned char *header, uint32_t cartridge_crc);
#define gba_smc_config_for_launch gba_smc_config_trial
#else
#define gba_smc_config_for_launch gba_smc_config
#endif

#endif
