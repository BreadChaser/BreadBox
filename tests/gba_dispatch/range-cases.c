/* Runs range-cases-cart.gba on the dynarec or the interpreter and prints
 * every case result: the 23 VRAM words after Cases 0..9, the state-load
 * case (10) and the cheat case (11). range.py compares them with mGBA. */
#include <libretro.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "profile.h"
#define INLINE inline
#include "common.h"

extern void gba_smc_config(unsigned, const unsigned char *, uint32_t);
extern void *map_jit_block(unsigned size);

bool bb_gba_jit(void **rom, void **ram, size_t rom_bytes, size_t ram_bytes)
{
    *rom = map_jit_block(rom_bytes + ram_bytes);
    *ram = *rom ? (char *)*rom + rom_bytes : NULL;
    return *rom != NULL;
}

static bool interpreter;
static uint16_t keys;

static bool env(unsigned cmd, void *p)
{
    if (cmd == RETRO_ENVIRONMENT_SET_PIXEL_FORMAT)
        return *(enum retro_pixel_format *)p == RETRO_PIXEL_FORMAT_RGB565;
    if (cmd == RETRO_ENVIRONMENT_GET_VARIABLE) {
        struct retro_variable *v = p;
        static const char *const values[][2] = {
            {"gpsp_bios", "builtin"}, {"gpsp_boot_mode", "game"}, {"gpsp_frameskip", "disabled"},
            {"gpsp_color_correction", "disabled"}, {"gpsp_frame_mixing", "disabled"},
            {"gpsp_sound_rate", "32768"},
        };
        if (!strcmp(v->key, "gpsp_drc")) {
            v->value = interpreter ? "disabled" : "enabled";
            return true;
        }
        for (size_t i = 0; i < sizeof(values) / sizeof(values[0]); i++)
            if (!strcmp(v->key, values[i][0])) {
                v->value = values[i][1];
                return true;
            }
        return false;
    }
    if (cmd == RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY || cmd == RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY) {
        *(const char **)p = "/nonexistent";
        return true;
    }
    return false;
}
static void video(const void *p, unsigned w, unsigned h, size_t pitch) { (void)p; (void)w; (void)h; (void)pitch; }
static size_t audio_batch(const int16_t *p, size_t n) { (void)p; return n; }
static void audio(int16_t l, int16_t r) { (void)l; (void)r; }
static void poll(void) {}
static int16_t input(unsigned port, unsigned dev, unsigned idx, unsigned id)
{
    (void)dev;
    if (port || idx)
        return 0;
    return id == RETRO_DEVICE_ID_JOYPAD_MASK ? keys : (keys >> id) & 1;
}

static unsigned result(unsigned index)
{
    uint16_t v;
    memcpy(&v, vram + index * 2, 2);
    return v;
}

static void frames(unsigned n)
{
    while (n--)
        retro_run();
}

int main(int argc, char **argv)
{
    if (argc != 3 && argc != 4)
        return 2;
    interpreter = !strcmp(argv[2], "interpreter");
    FILE *f = fopen(argv[1], "rb");
    if (!f)
        return 2;
    fseek(f, 0, SEEK_END);
    size_t len = (size_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *rom = malloc(len);
    if (!rom || fread(rom, 1, len, f) != len)
        return 2;
    fclose(f);
    gba_smc_config(23, rom, 0);
    retro_set_environment(env);
    retro_set_video_refresh(video);
    retro_set_audio_sample_batch(audio_batch);
    retro_set_audio_sample(audio);
    retro_set_input_poll(poll);
    retro_set_input_state(input);
    retro_init();
    struct retro_game_info game = { .path = argv[1], .data = rom, .size = len };
    if (!retro_load_game(&game) || !dynarec_enable != interpreter)
        return 3;

    if (argc == 4 && !strcmp(argv[3], "bulk")) {       /* bulk DMA differential check */
        extern u32 ewram_code_min, ewram_code_max, iwram_code_min, iwram_code_max, dma_bus_val;
        extern int bb_dma_bulk_transfer(unsigned dma_chan, int *usedcycles, cpu_alert_type *alert_out);
        struct bulk_case {
            u32 src, dst, len, sdir, ddir, ltype, rtype, stype, irq;
            u32 iw_min, iw_max, ew_min, ew_max;
            bool vram_interp, expect_fast;
        };
        const struct bulk_case tests[] = {
            /* Fast paths: INC/FIXED across VRAM, mirror VRAM, ROM page cross, untagged EWRAM/IWRAM, RELOAD, IRQ */
            {0x02000400, 0x06000100, 128, DMA_INCREMENT, DMA_INCREMENT, DMA_32BIT, DMA_NO_REPEAT, DMA_START_IMMEDIATELY, 1, ~0u, 0, ~0u, 0, false, true},
            {0x08007f00, 0x06002000, 128, DMA_INCREMENT, DMA_INCREMENT, DMA_32BIT, DMA_NO_REPEAT, DMA_START_IMMEDIATELY, 0, ~0u, 0, ~0u, 0, false, true},
            {0x03000200, 0x06018010,  40, DMA_INCREMENT, DMA_INCREMENT, DMA_16BIT, DMA_NO_REPEAT, DMA_START_IMMEDIATELY, 0, ~0u, 0, ~0u, 0, false, true},
            {0x02000102, 0x06000002,  19, DMA_FIXED,     DMA_INCREMENT, DMA_16BIT, DMA_NO_REPEAT, DMA_START_IMMEDIATELY, 0, ~0u, 0, ~0u, 0, false, true},
            {0x08000100, 0x02001000,  64, DMA_FIXED,     DMA_RELOAD,    DMA_32BIT, DMA_REPEAT,    DMA_START_VBLANK,      0, ~0u, 0, ~0u, 0, false, true},
            {0x02000800, 0x03001000,  32, DMA_INCREMENT, DMA_INCREMENT, DMA_16BIT, DMA_NO_REPEAT, DMA_START_IMMEDIATELY, 1, 0x0100, 0x0200, ~0u, 0, false, true},
            {0x06000100, 0x06001000,  24, DMA_INCREMENT, DMA_INCREMENT, DMA_32BIT, DMA_NO_REPEAT, DMA_START_IMMEDIATELY, 0, ~0u, 0, ~0u, 0, false, true},
            /* Fallbacks: overlap, VRAM mirror cross, tagged IWRAM/EWRAM, ROM OOB, vram_interp, dec, palette */
            {0x06000100, 0x06000120,  24, DMA_INCREMENT, DMA_INCREMENT, DMA_32BIT, DMA_NO_REPEAT, DMA_START_IMMEDIATELY, 0, ~0u, 0, ~0u, 0, false, false},
            {0x02000000, 0x06017fe0,  32, DMA_INCREMENT, DMA_INCREMENT, DMA_32BIT, DMA_NO_REPEAT, DMA_START_IMMEDIATELY, 0, ~0u, 0, ~0u, 0, false, false},
            {0x02000000, 0x030000f0,  16, DMA_INCREMENT, DMA_INCREMENT, DMA_32BIT, DMA_NO_REPEAT, DMA_START_IMMEDIATELY, 0, 0x0100, 0x0120, ~0u, 0, false, false},
            {0x03000000, 0x02000200,  16, DMA_INCREMENT, DMA_INCREMENT, DMA_32BIT, DMA_NO_REPEAT, DMA_START_IMMEDIATELY, 0, ~0u, 0, 0x0200, 0x0240, false, false},
            {0x08020000, 0x06000000,  16, DMA_INCREMENT, DMA_INCREMENT, DMA_32BIT, DMA_NO_REPEAT, DMA_START_IMMEDIATELY, 0, ~0u, 0, ~0u, 0, false, false},
            {0x02000000, 0x03001000,  16, DMA_INCREMENT, DMA_INCREMENT, DMA_32BIT, DMA_NO_REPEAT, DMA_START_IMMEDIATELY, 0, ~0u, 0, ~0u, 0, true,  false},
            {0x02000400, 0x06000400,  16, DMA_DECREMENT, DMA_INCREMENT, DMA_32BIT, DMA_NO_REPEAT, DMA_START_IMMEDIATELY, 0, ~0u, 0, ~0u, 0, false, false},
            {0x02000400, 0x05000000,  16, DMA_INCREMENT, DMA_INCREMENT, DMA_32BIT, DMA_NO_REPEAT, DMA_START_IMMEDIATELY, 0, ~0u, 0, ~0u, 0, false, false},
            /* Tagged-range edge boundaries: [code_min, code_max + 8) in both IWRAM and EWRAM */
            {0x02000400, 0x03000120,  16, DMA_INCREMENT, DMA_INCREMENT, DMA_32BIT, DMA_NO_REPEAT, DMA_START_IMMEDIATELY, 0, 0x0100, 0x0120, ~0u, 0, false, false},
            {0x02000400, 0x03000124,  16, DMA_INCREMENT, DMA_INCREMENT, DMA_32BIT, DMA_NO_REPEAT, DMA_START_IMMEDIATELY, 0, 0x0100, 0x0120, ~0u, 0, false, false},
            {0x02000400, 0x03000126,  16, DMA_INCREMENT, DMA_INCREMENT, DMA_16BIT, DMA_NO_REPEAT, DMA_START_IMMEDIATELY, 0, 0x0100, 0x0120, ~0u, 0, false, false},
            {0x02000400, 0x03000128,  16, DMA_INCREMENT, DMA_INCREMENT, DMA_32BIT, DMA_NO_REPEAT, DMA_START_IMMEDIATELY, 0, 0x0100, 0x0120, ~0u, 0, false, true},
            {0x02000400, 0x030000c0,  16, DMA_INCREMENT, DMA_INCREMENT, DMA_32BIT, DMA_NO_REPEAT, DMA_START_IMMEDIATELY, 0, 0x0100, 0x0120, ~0u, 0, false, true},
            {0x02000400, 0x030000c4,  16, DMA_INCREMENT, DMA_INCREMENT, DMA_32BIT, DMA_NO_REPEAT, DMA_START_IMMEDIATELY, 0, 0x0100, 0x0120, ~0u, 0, false, false},
            {0x02000400, 0x030000e2,  16, DMA_INCREMENT, DMA_INCREMENT, DMA_16BIT, DMA_NO_REPEAT, DMA_START_IMMEDIATELY, 0, 0x0100, 0x0120, ~0u, 0, false, false},
            {0x03000400, 0x02000240,  16, DMA_INCREMENT, DMA_INCREMENT, DMA_32BIT, DMA_NO_REPEAT, DMA_START_IMMEDIATELY, 0, ~0u, 0, 0x0200, 0x0240, false, false},
            {0x03000400, 0x02000244,  16, DMA_INCREMENT, DMA_INCREMENT, DMA_32BIT, DMA_NO_REPEAT, DMA_START_IMMEDIATELY, 0, ~0u, 0, 0x0200, 0x0240, false, false},
            {0x03000400, 0x02000246,  16, DMA_INCREMENT, DMA_INCREMENT, DMA_16BIT, DMA_NO_REPEAT, DMA_START_IMMEDIATELY, 0, ~0u, 0, 0x0200, 0x0240, false, false},
            {0x03000400, 0x02000248,  16, DMA_INCREMENT, DMA_INCREMENT, DMA_32BIT, DMA_NO_REPEAT, DMA_START_IMMEDIATELY, 0, ~0u, 0, 0x0200, 0x0240, false, true},
            {0x03000400, 0x020001c0,  16, DMA_INCREMENT, DMA_INCREMENT, DMA_32BIT, DMA_NO_REPEAT, DMA_START_IMMEDIATELY, 0, ~0u, 0, 0x0200, 0x0240, false, true},
            {0x03000400, 0x020001c4,  16, DMA_INCREMENT, DMA_INCREMENT, DMA_32BIT, DMA_NO_REPEAT, DMA_START_IMMEDIATELY, 0, ~0u, 0, 0x0200, 0x0240, false, false},
            {0x03000400, 0x020001e2,  16, DMA_INCREMENT, DMA_INCREMENT, DMA_16BIT, DMA_NO_REPEAT, DMA_START_IMMEDIATELY, 0, ~0u, 0, 0x0200, 0x0240, false, false},
        };
        u8 *vref = malloc(96 * 1024), *eref = malloc(256 * 1024), *iref = malloc(32 * 1024);
        if (!vref || !eref || !iref) return 5;
        for (size_t i = 0; i < sizeof(tests) / sizeof(tests[0]); i++) {
            const struct bulk_case *tc = &tests[i];
            for (unsigned k = 0; k < 256 * 1024; k++) ewram[k] = (u8)((k * 37u + i) & 0xffu);
            for (unsigned k = 0; k < 32 * 1024; k++) iwram[0x8000 + k] = (u8)((k * 53u + i + 7) & 0xffu);
            for (unsigned k = 0; k < 96 * 1024; k++) vram[k] = (u8)((k * 19u + i + 3) & 0xffu);
            iwram_code_min = tc->iw_min; iwram_code_max = tc->iw_max;
            ewram_code_min = tc->ew_min; ewram_code_max = tc->ew_max;
            vram_interpreter_active = tc->vram_interp;
            gba_journal_enabled = 1; gba_journal_pending = 0;
            memset(gba_journal_vram, 0, sizeof(gba_journal_vram));
            dma_bus_val = 0x13572468u;
            io_registers[REG_DMA3CNT_H] = 0x8000u;
            io_registers[REG_IF] = 0;
            dma[3] = (dma_transfer_type){
                .source_address = tc->src, .dest_address = tc->dst,
                .length = tc->len, .repeat_type = tc->rtype, .direct_sound_channel = 0,
                .source_direction = tc->sdir, .dest_direction = tc->ddir,
                .length_type = tc->ltype, .start_type = tc->stype, .irq = tc->irq,
            };
            int cyc_ref = 100;
            cpu_alert_type al_ref = dma_transfer(3, &cyc_ref);
            u32 bus_ref = dma_bus_val, saddr_ref = dma[3].source_address, daddr_ref = dma[3].dest_address;
            u32 stype_ref = dma[3].start_type, cnt_ref = io_registers[REG_DMA3CNT_H], if_ref = io_registers[REG_IF];
            u32 jv_ref[96], jp_ref = gba_journal_pending;
            memcpy(jv_ref, gba_journal_vram, sizeof(jv_ref));
            memcpy(vref, vram, 96 * 1024);
            memcpy(eref, ewram, 256 * 1024);
            memcpy(iref, iwram + 0x8000, 32 * 1024);

            for (unsigned k = 0; k < 256 * 1024; k++) ewram[k] = (u8)((k * 37u + i) & 0xffu);
            for (unsigned k = 0; k < 32 * 1024; k++) iwram[0x8000 + k] = (u8)((k * 53u + i + 7) & 0xffu);
            for (unsigned k = 0; k < 96 * 1024; k++) vram[k] = (u8)((k * 19u + i + 3) & 0xffu);
            gba_journal_enabled = 1; gba_journal_pending = 0;
            memset(gba_journal_vram, 0, sizeof(gba_journal_vram));
            dma_bus_val = 0x13572468u;
            io_registers[REG_DMA3CNT_H] = 0x8000u;
            io_registers[REG_IF] = 0;
            dma[3] = (dma_transfer_type){
                .source_address = tc->src, .dest_address = tc->dst,
                .length = tc->len, .repeat_type = tc->rtype, .direct_sound_channel = 0,
                .source_direction = tc->sdir, .dest_direction = tc->ddir,
                .length_type = tc->ltype, .start_type = tc->stype, .irq = tc->irq,
            };
            int cyc_fast = 100;
            cpu_alert_type al_fast = CPU_ALERT_NONE;
            int took_fast = bb_dma_bulk_transfer(3, &cyc_fast, &al_fast);
            if (!!took_fast != tc->expect_fast) {
                fprintf(stderr, "bulk case %zu: took_fast=%d expected=%d\n", i, took_fast, (int)tc->expect_fast);
                return 6;
            }
            if (!took_fast)
                al_fast = dma_transfer(3, &cyc_fast);
            if (al_fast != al_ref || cyc_fast != cyc_ref || dma_bus_val != bus_ref ||
                dma[3].source_address != saddr_ref || dma[3].dest_address != daddr_ref ||
                dma[3].start_type != stype_ref || io_registers[REG_DMA3CNT_H] != cnt_ref ||
                io_registers[REG_IF] != if_ref || gba_journal_pending != jp_ref ||
                memcmp(gba_journal_vram, jv_ref, sizeof(jv_ref)) != 0 ||
                memcmp(vram, vref, 96 * 1024) != 0 ||
                memcmp(ewram, eref, 256 * 1024) != 0 ||
                memcmp(iwram + 0x8000, iref, 32 * 1024) != 0) {
                fprintf(stderr, "bulk case %zu: state mismatch\n", i);
                return 7;
            }
        }
        /* Non-adjacent 32 KiB ROM pages: verify the bulk loop splits at the 0x8000 page boundary. */
        u8 *rom_slab = malloc(3 * 0x8000);
        if (!rom_slab) return 5;
        u8 *pg1 = rom_slab;
        u8 *pg0 = rom_slab + 0x8000;
        u8 *guard = rom_slab + 0x10000;
        for (unsigned k = 0; k < 0x8000; k++) {
            pg0[k] = (u8)((k * 41u + 5u) & 0xffu);
            pg1[k] = (u8)((k * 73u + 11u) & 0xffu);
            guard[k] = 0xa5u;
        }
        u32 p0_idx = 0x08000000u >> 15;
        u8 *saved_p0 = memory_map_read[p0_idx];
        u8 *saved_p1 = memory_map_read[p0_idx + 1];
        memory_map_read[p0_idx] = pg0;
        memory_map_read[p0_idx + 1] = pg1;
        for (unsigned k = 0; k < 96 * 1024; k++) vram[k] = (u8)((k * 17u + 1u) & 0xffu);
        iwram_code_min = ~0u; iwram_code_max = 0;
        ewram_code_min = ~0u; ewram_code_max = 0;
        vram_interpreter_active = false;
        gba_journal_enabled = 1; gba_journal_pending = 0;
        memset(gba_journal_vram, 0, sizeof(gba_journal_vram));
        dma_bus_val = 0x13572468u;
        io_registers[REG_DMA3CNT_H] = 0x8000u;
        io_registers[REG_IF] = 0;
        dma[3] = (dma_transfer_type){
            .source_address = 0x08007f00u, .dest_address = 0x06002000u,
            .length = 128, .repeat_type = DMA_NO_REPEAT, .direct_sound_channel = 0,
            .source_direction = DMA_INCREMENT, .dest_direction = DMA_INCREMENT,
            .length_type = DMA_32BIT, .start_type = DMA_START_IMMEDIATELY, .irq = 0,
        };
        int cyc_ref = 100;
        cpu_alert_type al_ref = dma_transfer(3, &cyc_ref);
        u32 bus_ref = dma_bus_val, saddr_ref = dma[3].source_address, daddr_ref = dma[3].dest_address;
        u32 jv_ref[96], jp_ref = gba_journal_pending;
        memcpy(jv_ref, gba_journal_vram, sizeof(jv_ref));
        memcpy(vref, vram, 96 * 1024);

        for (unsigned k = 0; k < 96 * 1024; k++) vram[k] = (u8)((k * 17u + 1u) & 0xffu);
        gba_journal_enabled = 1; gba_journal_pending = 0;
        memset(gba_journal_vram, 0, sizeof(gba_journal_vram));
        dma_bus_val = 0x13572468u;
        io_registers[REG_DMA3CNT_H] = 0x8000u;
        io_registers[REG_IF] = 0;
        dma[3] = (dma_transfer_type){
            .source_address = 0x08007f00u, .dest_address = 0x06002000u,
            .length = 128, .repeat_type = DMA_NO_REPEAT, .direct_sound_channel = 0,
            .source_direction = DMA_INCREMENT, .dest_direction = DMA_INCREMENT,
            .length_type = DMA_32BIT, .start_type = DMA_START_IMMEDIATELY, .irq = 0,
        };
        int cyc_fast = 100;
        cpu_alert_type al_fast = CPU_ALERT_NONE;
        int took_fast = bb_dma_bulk_transfer(3, &cyc_fast, &al_fast);
        memory_map_read[p0_idx] = saved_p0;
        memory_map_read[p0_idx + 1] = saved_p1;
        free(rom_slab);
        if (!took_fast || al_fast != al_ref || cyc_fast != cyc_ref || dma_bus_val != bus_ref ||
            dma[3].source_address != saddr_ref || dma[3].dest_address != daddr_ref ||
            gba_journal_pending != jp_ref || memcmp(gba_journal_vram, jv_ref, sizeof(jv_ref)) != 0 ||
            memcmp(vram, vref, 96 * 1024) != 0) {
            fprintf(stderr, "bulk non-adjacent ROM page case failed (took_fast=%d)\n", took_fast);
            return 8;
        }
        free(vref); free(eref); free(iref);
        printf("bulk %zu\n", sizeof(tests) / sizeof(tests[0]) + 1);
        return 0;
    }
    if (argc == 4 && !strcmp(argv[3], "dma")) {        /* the DMA range cart */
        frames(1);
        uint64_t flushes_before = gpsp_profile[17];
        frames(1);
        uint64_t flushes_mid = gpsp_profile[17];
        frames(2);
        uint64_t flushes_after = gpsp_profile[17];
        if (!interpreter) {
            extern cpu_alert_type smc_dma_transfer(unsigned channel, int *cycles);
            extern void smc_dma_flush(void);
            /* Two DMAs targeting different tagged RAM banks before one smc_dma_flush()
             * must fall back to a full RAM cache flush (both 0x02000500 and 0x03000800
             * were freshly translated at the end of Frame 2). */
            static const u32 stub_ew[2] = {0xe3a0008du, 0xe12fff1eu};
            static const u32 stub_iw[2] = {0xe3a0008eu, 0xe12fff1eu};
            memcpy(ewram + 0x1000, stub_ew, sizeof(stub_ew));
            memcpy(iwram + 0x8000 + 0x1000, stub_iw, sizeof(stub_iw));
            dma[1] = (dma_transfer_type){
                .source_address = 0x02001000u, .dest_address = 0x02000500u,
                .length = 2, .repeat_type = DMA_NO_REPEAT, .direct_sound_channel = 0,
                .source_direction = DMA_INCREMENT, .dest_direction = DMA_INCREMENT,
                .length_type = DMA_32BIT, .start_type = DMA_START_IMMEDIATELY, .irq = 0,
            };
            dma[2] = (dma_transfer_type){
                .source_address = 0x03001000u, .dest_address = 0x03000800u,
                .length = 2, .repeat_type = DMA_NO_REPEAT, .direct_sound_channel = 0,
                .source_direction = DMA_INCREMENT, .dest_direction = DMA_INCREMENT,
                .length_type = DMA_32BIT, .start_type = DMA_START_IMMEDIATELY, .irq = 0,
            };
            int c1 = 0, c2 = 0;
            uint64_t f0 = gpsp_profile[17];
            cpu_alert_type a1 = smc_dma_transfer(1, &c1);
            cpu_alert_type a2 = smc_dma_transfer(2, &c2);
            smc_dma_flush();
            uint64_t f1 = gpsp_profile[17];
            if (!(a1 & CPU_ALERT_SMC) || !(a2 & CPU_ALERT_SMC) || (f1 - f0) != 1) {
                fprintf(stderr, "two-bank smc_dma_flush failed: a1=%u a2=%u flushes=%llu\n",
                        (unsigned)a1, (unsigned)a2, (unsigned long long)(f1 - f0));
                return 9;
            }
        }
        printf("dma");
        for (unsigned i = 0; i < 13; i++)
            printf(" %u", result(i));
        printf(" flushes %llu %llu\n",
               (unsigned long long)(flushes_mid - flushes_before),
               (unsigned long long)(flushes_after - flushes_mid));
        return 0;
    }
    if (argc == 4 && !strcmp(argv[3], "halfword")) {   /* the halfword cart */
        frames(6);
        printf("halfword");
        for (unsigned i = 0; i < 10; i++)
            printf(" %u", result(i));
        printf("\n");
        return 0;
    }
    if (argc == 4) {                          /* the PUSH with LR cart */
        frames(4);
        printf("push");
        for (unsigned i = 0; i < 6; i++)
            printf(" %u", result(i));
        char code[64];
        unsigned hook = (unsigned)strtoul(argv[3], NULL, 16);
        snprintf(code, sizeof(code), "%08X 0000 83000800 0045", 0x10000000u | (hook & 0x01ffffffu));
        retro_cheat_set(0, true, code);
        frames(4);
        printf(" %u\n", result(5));
        return 0;
    }
    frames(5);
    printf("cases");
    for (unsigned i = 0; i < 23; i++)
        printf(" %u", result(i));
    printf("\n");

    /* Case 10: save, patch the routine (A held), load the state again. */
    size_t size = retro_serialize_size();
    void *state = malloc(size);
    if (!state || !retro_serialize(state, size))
        return 4;
    unsigned saved = result(20);
    keys = 1u << RETRO_DEVICE_ID_JOYPAD_A;
    frames(3);
    keys = 0;
    unsigned patched = result(20);
    if (!retro_unserialize(state, size))
        return 4;
    frames(3);
    printf("state %u %u %u\n", saved, patched, result(20));

    /* Case 11: a CodeBreaker 16-bit write patches the routine at 03000a00. */
    unsigned before = result(21);
    retro_cheat_set(0, true, "83000A00 0077");
    frames(4);
    printf("cheat %u %u\n", before, result(21));
    free(state);
    retro_unload_game();
    retro_deinit();
    free(rom);
    return 0;
}
