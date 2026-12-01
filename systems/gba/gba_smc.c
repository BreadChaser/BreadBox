/* GPL-2.0-or-later. Cartridge-specific dynarec configuration. */
#include "gba_smc.h"
#include "../../gba-core/gpsp_config.h"

extern unsigned gpsp_gba_smc_unchanged;
extern unsigned gpsp_gba_ram_cache_capacity;
extern void gpsp_gba_cpu_config(unsigned options);

__attribute__((section(".gba_smc.text")))
void gba_smc_config(unsigned cpu_options, const unsigned char *header, uint32_t cartridge_crc)
{
    /* The same bytes are repeatedly installed into Star X's IWRAM code.
     * Accept the sampled or legacy full fingerprint of the tested cartridge.
     * Other games keep the original flush schedule, which can affect event timing. */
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
