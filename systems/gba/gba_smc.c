/* GPL-2.0-or-later. Cartridge-specific dynarec configuration. */
#include "gba_smc.h"
#include "../../gba-core/gpsp_config.h"
#if BB_GBA_TRIAL_MIXER
#include "gba_native_mixer.h"
#endif

extern unsigned gpsp_gba_smc_unchanged;
extern unsigned gpsp_gba_ram_cache_capacity;
extern void gpsp_gba_cpu_config(unsigned options);

__attribute__((section(".gba_smc.text")))
void gba_smc_config(unsigned cpu_options, const unsigned char *header, uint32_t cartridge_crc)
{
    /* These cartridges repeatedly install the same bytes into IWRAM. Keep the
     * original flush schedule elsewhere, since it can affect event timing. */
    const unsigned char *code = header + 0xac;
    gpsp_gba_smc_unchanged = code[0]=='A' && code[1]=='S' && code[2]=='8' && code[3]=='E' &&
        (cartridge_crc==0x09d0fab3u || cartridge_crc==0x8b02b2b1u);
    /* Driver 2 spends most of this scene in translated RAM code. It
     * outgrows the ordinary cache even with no tagged code writes. */
    gpsp_gba_ram_cache_capacity = code[0]=='A' && code[1]=='D' && code[2]=='U' && code[3]=='E' &&
        (cartridge_crc==0x386f7a56u || cartridge_crc==0xbbe2a163u)
        ? RAM_TRANSLATION_CACHE_LARGE_SIZE : RAM_TRANSLATION_CACHE_SMALL_SIZE;
    gpsp_gba_cpu_config(cpu_options);
}

#if BB_GBA_TRIAL_GOLF || BB_GBA_TRIAL_MIXER || BB_GBA_TRIAL_RAM_GROW
__attribute__((section(".gba_smc_trial.text")))
void gba_smc_config_trial(unsigned cpu_options, const unsigned char *header, uint32_t cartridge_crc)
{
    gba_smc_config(cpu_options, header, cartridge_crc);
#if BB_GBA_TRIAL_RAM_GROW
    gpsp_gba_ram_cache_capacity = RAM_TRANSLATION_CACHE_SMALL_SIZE;
#endif
#if BB_GBA_TRIAL_MIXER
    gba_mixer_reset();
#endif
#if BB_GBA_TRIAL_GOLF
    /* Keep this scoped to the tested cartridges. In Mortal Kombat, suppressing
     * the logical reset for an identical store moves HBlank service 7 cycles
     * earlier, even though the store leaves guest code bytes unchanged. */
    const unsigned char *code = header + 0xac;
    gpsp_gba_smc_unchanged |= code[0]=='B' && code[1]=='M' && code[2]=='G' && code[3]=='E' &&
        (cartridge_crc==0xd5ed861au || cartridge_crc==0xd56c2e54u);
#endif
}
#endif
