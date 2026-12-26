#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gba_smc.h"
#include "../../gba-core/gpsp_config.h"
extern unsigned gba_smc_unchanged;
unsigned gpsp_gba_ram_cache_capacity;
unsigned flushes, resumes, thumb_resumes;
extern void arm_store_test_done(void);
uintptr_t block_lookup_address_arm(unsigned pc) {
    assert(pc == 0x03009904);
    ++resumes;
    return (uintptr_t)&arm_store_test_done;
}
uintptr_t block_lookup_address_thumb(unsigned pc) {
    ++thumb_resumes;
    return block_lookup_address_arm(pc);
}
static unsigned selected_cpu_options;
void gpsp_gba_cpu_config(unsigned options) { selected_cpu_options = options; }
void flush_translation_cache_ram(void) { ++flushes; }
/* A changed store interprets the rest of the write burst, then drops the
 * translations once (cpu.cc); the fake reports no cycles used. */
unsigned bursts;
unsigned execute_ram_burst(unsigned cycles) { (void)cycles; ++bursts; return 0; }
/* The storm decision (cpu.cc): outside a storm it flushes, the original path. */
static unsigned storm;
/* The FireRed idle stub (arm_stub.S) links against this; the test never takes it. */
int firered_idle_cycles(int cycles, unsigned last, unsigned base, unsigned mask) { (void)last; (void)base; (void)mask; return cycles; }
unsigned smc_code_change(void) { if (storm) return 1; flush_translation_cache_ram(); return 0; }
unsigned invoke(void *, unsigned, unsigned, unsigned);
int main(void) {
    unsigned char header[192] = {0};
    memcpy(header+0xac, "AS8E", 4);
    gba_smc_config_for_launch(23, header, 0x09d0fab3);
    assert(gba_smc_unchanged && selected_cpu_options==23);
    gba_smc_config_for_launch(17, header, 0x8b02b2b1);
    assert(gba_smc_unchanged && selected_cpu_options==17);
    gba_smc_config_for_launch(23, header, 0);
    assert(!gba_smc_unchanged);
    header[0xac] = 'B';
    gba_smc_config_for_launch(23, header, 0x8b02b2b1);
    assert(!gba_smc_unchanged);

    memcpy(header+0xac, "BMGE", 4);
    gba_smc_config_for_launch(23, header, 0xd5ed861a);
    assert(selected_cpu_options==23 && gpsp_gba_ram_cache_capacity == RAM_TRANSLATION_CACHE_SMALL_SIZE);
#if BB_GBA_TRIAL_GOLF
    assert(gba_smc_unchanged);
    gba_smc_config_for_launch(17, header, 0xd56c2e54);
    assert(gba_smc_unchanged && selected_cpu_options==17);
    gba_smc_config_for_launch(23, header, 0);
    assert(!gba_smc_unchanged);
    gba_smc_config_for_launch(23, header, 0x8b02b2b1);
    assert(!gba_smc_unchanged);
    memcpy(header+0xac, "AS8E", 4);
    gba_smc_config_for_launch(23, header, 0xd56c2e54);
    assert(!gba_smc_unchanged);
    const char *wrong_golf[] = { "CMGE", "BAGE", "BMXE", "BMGJ" };
    for (unsigned i = 0; i < 4; ++i) {
        memcpy(header+0xac, wrong_golf[i], 4);
        gba_smc_config_for_launch(23, header, 0xd56c2e54);
        assert(!gba_smc_unchanged);
    }
#else
    assert(!gba_smc_unchanged);
#endif

    assert(gpsp_gba_ram_cache_capacity == RAM_TRANSLATION_CACHE_SMALL_SIZE);
    memcpy(header+0xac, "ADUE", 4);
    gba_smc_config_for_launch(23, header, 0x386f7a56);
    assert(!gba_smc_unchanged && gpsp_gba_ram_cache_capacity == RAM_TRANSLATION_CACHE_LARGE_SIZE);
    gba_smc_config_for_launch(23, header, 0xbbe2a163);
    assert(gpsp_gba_ram_cache_capacity == RAM_TRANSLATION_CACHE_LARGE_SIZE);
    gba_smc_config_for_launch(23, header, 0);
    assert(gpsp_gba_ram_cache_capacity == RAM_TRANSLATION_CACHE_SMALL_SIZE);

    unsigned char *buffer = calloc(1, 0xb0100);
    assert(buffer);
    unsigned char *cpu = buffer + 0xb0000;
    unsigned cases = 0;
    for (storm = 0; storm < 2; ++storm)
    for (unsigned region = 0; region < 2; ++region) {
        unsigned char *data = cpu - (region ? 0x80000 : 0xa0000);
        unsigned char *tags = cpu - (region ? 0x40000 : 0xa8000);
        for (unsigned exponent = 0; exponent < 3; ++exponent) {
            unsigned width = 1u << exponent;
            unsigned mask = UINT32_MAX >> ((4 - width)*8);
            for (unsigned lane = 0; lane < 4; ++lane)
            for (unsigned mirror = 0; mirror < 2; ++mirror)
            for (unsigned enabled = 0; enabled < 2; ++enabled)
            for (unsigned tagged = 0; tagged < 2; ++tagged)
            for (unsigned changed = 0; changed < 2; ++changed)
            for (unsigned thumb = 0; thumb < 2; ++thumb) {
                const uint32_t original = 0xc9aabbcc;
                unsigned address = 0x100 + lane;
                unsigned aligned = address & ~(width - 1);
                unsigned shift = (aligned & 3)*8;
                unsigned value = ((original >> shift) & mask) ^ (changed ? 1 : 0);
                value |= ~mask;       /* High register bits don't reach narrow memory. */
                uint32_t expect = (original & ~(mask << shift)) | ((value & mask) << shift);
                memcpy(data+0x100, &original, 4);
                memset(tags+0x100, 0, 4);
                tags[aligned+width-1] = tagged;
                unsigned *pc = (unsigned *)(cpu+60);
                *pc = 0;
                pc[1] = thumb ? 0x20 : 0;
                flushes = bursts = resumes = thumb_resumes = 0;
                gba_smc_unchanged = enabled;
                unsigned flags = invoke(cpu, address | (mirror ? 0x800000 : 0),
                                        value, region*3+exponent);
                uint32_t actual;
                memcpy(&actual, data+0x100, 4);
                assert(actual == expect);
                /* In a storm a changed store starts a burst; otherwise it flushes as
                 * before. An unchanged one flushes only without the unchanged-write check. */
                assert(resumes == tagged && flushes == (tagged && (changed ? !storm : !enabled)));
                assert(bursts == (tagged && changed && storm));
                assert(thumb_resumes == (tagged && thumb));
                assert(*pc == (tagged ? 0x03009904 : 0));
                assert((flags & 0xf0000000) == 0xa0000000);
                ++cases;
            }
        }
    }
    free(buffer);
    printf("ARM tagged RAM stores: %u width, alignment, mirror and value cases passed\n", cases);
    return 0;
}
