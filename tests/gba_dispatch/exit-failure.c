#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <libretro.h>
#include "gba_smc.h"
#include "profile.h"

extern unsigned dynarec_enable, gba_ram_cache_capacity;
extern void *map_jit_block(unsigned bytes);

enum { RAM_FLUSHES = 17 };

static FILE *transcript;
static size_t audio_pairs, nonzero_samples;
static unsigned frame, pictures;
static bool exercise_reuse;
static const char *range_test;
static bool use_interpreter;
static bool exercise_capacity;
static bool exercise_mismatch;
/* The heap refuses the full pool (fragmented) or every pool size (no room). */
static bool exercise_fragmented;
static bool exercise_no_room;
extern unsigned gba_reuse_verify_hits[2];
extern unsigned gba_reuse_verify_active_flushes;
extern bool gba_reuse_verify_corrupt_next;
extern size_t gba_reuse_verify_refuse_above;
extern uint32_t gba_reuse_verify_budget(void);
extern bool gba_reuse_verify_active(void);
static uint16_t last_pixel;
static bool picture_changed;

/* The serialized RTC base includes the clock at content load. */
time_t time(time_t *value)
{
    const time_t now = 1700000000;
    if (value)
        *value = now;
    return now;
}

bool bb_gba_jit(void **rom, void **ram, size_t rom_bytes, size_t ram_bytes)
{
    *rom = map_jit_block(rom_bytes + ram_bytes);
    *ram = *rom ? (char *)*rom + rom_bytes : NULL;
    return *rom != NULL;
}

static bool environment(unsigned command, void *data)
{
    switch (command) {
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
        return *(enum retro_pixel_format *)data == RETRO_PIXEL_FORMAT_RGB565;
    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
        *(bool *)data = false;
        return true;
    case RETRO_ENVIRONMENT_GET_CAN_DUPE:
        *(bool *)data = true;
        return true;
    case RETRO_ENVIRONMENT_GET_VARIABLE: {
        struct retro_variable *var = data;
        if (use_interpreter && !strcmp(var->key, "gpsp_drc")) {
            var->value = "disabled";
            return true;
        }
        static const char *const options[][2] = {
            {"gpsp_drc", "enabled"},
            {"gpsp_bios", "builtin"},
            {"gpsp_boot_mode", "game"},
            {"gpsp_sound_rate", "32768"},
            {"gpsp_rtc_time_source", "deterministic"},
            {"gpsp_frameskip", "disabled"},
        };
        for (size_t i = 0; i < sizeof(options) / sizeof(options[0]); ++i) {
            if (strcmp(var->key, options[i][0]) == 0) {
                var->value = options[i][1];
                return true;
            }
        }
        var->value = NULL;
        return false;
    }
    default:
        return false;
    }
}

static void record(const void *data, size_t size, size_t count)
{
    /* The two cores can emit different boot pixels before mode 3 settles.
     * The patch is driven by input from frame 2, after both callers ran. */
    if (!range_test || frame)
        assert(fwrite(data, size, count, transcript) == count);
}

static void video(const void *pixels, unsigned width, unsigned height, size_t pitch)
{
    assert(pixels && width == 240 && height == 160);
    uint16_t first_pixel;
    memcpy(&first_pixel, pixels, sizeof(first_pixel));
    picture_changed |= pictures && first_pixel != last_pixel;
    last_pixel = first_pixel;
    for (unsigned y = 0; y < height; ++y)
        record((const char *)pixels + y * pitch, sizeof(uint16_t), width);
    ++pictures;
}

static size_t audio(const int16_t *samples, size_t pairs)
{
    record(&pairs, sizeof(pairs), 1);
    record(samples, sizeof(int16_t), pairs * 2);
    for (size_t n = 0; n < pairs * 2; ++n)
        nonzero_samples += samples[n] != 0;
    audio_pairs += pairs;
    return pairs;
}

static void sample(int16_t left, int16_t right)
{
    int16_t pair[] = { left, right };
    audio(pair, 1);
}

static void poll(void) {}

static int16_t input(unsigned port, unsigned device, unsigned index, unsigned id)
{
    (void)device;
    if (port || index)
        return 0;
    uint16_t mask = (frame / 4) & 1 ? 1u << RETRO_DEVICE_ID_JOYPAD_A : 0;
    if (range_test) {
        unsigned button = RETRO_DEVICE_ID_JOYPAD_A;
        if (!strcmp(range_test, "stm"))
            button = RETRO_DEVICE_ID_JOYPAD_B;
        else if (!strcmp(range_test, "halfword"))
            button = RETRO_DEVICE_ID_JOYPAD_SELECT;
        else if (!strcmp(range_test, "push-lr"))
            button = RETRO_DEVICE_ID_JOYPAD_START;
        mask = frame >= 2 ? 1u << button : 0;
    }
    if (exercise_capacity && frame >= 70 && frame < 73)
        mask |= 1u << RETRO_DEVICE_ID_JOYPAD_L;
    if (exercise_reuse && !exercise_mismatch && frame >= (exercise_capacity ? 84u : 70u))
        mask |= 1u << RETRO_DEVICE_ID_JOYPAD_B;
    if (id == RETRO_DEVICE_ID_JOYPAD_MASK)
        return mask;
    return id < 16 && ((mask >> id) & 1);
}


/* Exit-list allocation failure: the first deferred-exit allocation after a
 * full cache reset fails once; the lookup retry must translate again. */
extern void term_dynarec_caches(void);
extern void flush_dynarec_caches(void);
extern uint32_t reg[];
extern uint8_t *block_lookup_address_arm(uint32_t pc);
static int fail_armed, failed;
static size_t fail_bytes;   /* 0: first allocation after the reset; else a growth to this size */
static uint32_t failed_pc_region;
static bool refuse_range_table, refused_range_table;
void *__real_malloc(size_t bytes);
void *__wrap_malloc(size_t bytes)
{
    if (refuse_range_table && bytes >= 2048 * 2 * sizeof(uint32_t) && bytes < 2048 * 2 * sizeof(uint32_t) + 1024) {  /* the table, with the range state behind it */
        refused_range_table = true;
        return NULL;
    }
    return __real_malloc(bytes);
}

void *__real_realloc(void *pointer, size_t bytes);
void *__wrap_realloc(void *pointer, size_t bytes)
{
    if (fail_armed && (fail_bytes ? bytes == fail_bytes : !pointer && bytes == 128 * 3 * sizeof(uint32_t))) {
        fail_armed = 0;
        ++failed;
        failed_pc_region = reg[15] >> 24;
        return NULL;
    }
    return __real_realloc(pointer, bytes);
}

int main(int argc, char **argv)
{
    assert(argc == 4);
    unsigned reset_frame = strtoul(argv[3], NULL, 10);
    bool inject = argv[2][0] != 'n';
    range_test = getenv("RANGE_CHECK");
    use_interpreter = range_test && getenv("INTERPRETER");
    if (argv[2][0] == 'g')
        fail_bytes = strtoul(argv[2] + 1, NULL, 10) * 3 * sizeof(uint32_t);
    FILE *file = fopen(argv[1], "rb");
    assert(file && fseek(file, 0, SEEK_END) == 0);
    long length = ftell(file);
    assert(length >= 192 && fseek(file, 0, SEEK_SET) == 0);
    unsigned char *cart = malloc(length);
    assert(cart && fread(cart, 1, length, file) == (size_t)length);
    assert(fclose(file) == 0);
    transcript = stdout;
    gba_smc_config(23, cart, 0);
    retro_set_environment(environment);
    retro_set_video_refresh(video);
    retro_set_audio_sample_batch(audio);
    retro_set_audio_sample(sample);
    retro_set_input_poll(poll);
    retro_set_input_state(input);
    refuse_range_table = range_test && getenv("REFUSE_RANGE_TABLE");
    retro_init();
    struct retro_game_info game = { .path = argv[1], .data = cart, .size = length };
    assert(retro_load_game(&game) && !!dynarec_enable == !use_interpreter);
    if (getenv("SLOT_ZERO")) {
        /* A one-instruction IWRAM block at guest offset 0 leaves the IWRAM code
         * range at 0..0; a leaf in EWRAM takes native offset 0 first, so the
         * IWRAM block's own offset is nonzero. A flush must still drop it. */
        extern uint8_t iwram[], ewram[];
        extern uint8_t *ram_translation_cache;
        extern uint32_t iwram_code_min, iwram_code_max;
        const uint32_t bx_lr = 0xe12fff1e;
        const uint32_t branch_to_bridge = 0xea000000 | (((0x01800000u - 0x03000008u) >> 2) & 0xffffff);
        flush_dynarec_caches();
        memcpy(ewram + 0x40, &bx_lr, 4);
        memcpy(iwram + 0x8000, &branch_to_bridge, 4);
        assert(block_lookup_address_arm(0x02000040) == ram_translation_cache);
        assert(block_lookup_address_arm(0x03000000) > ram_translation_cache);
        assert(iwram_code_min == 0 && iwram_code_max == 0);
    }
    uint8_t *callers[2] = { NULL, NULL };
    uint8_t *old_target = NULL;
    unsigned long long before[20];
    extern unsigned gba_smc_range_drops;
    extern uint32_t arm_iwram_dispatch[];
    if (fail_bytes)
        fail_armed = inject;   /* a growth can happen at any point */
    for (frame = 0; frame < 16; ++frame) {
        if (frame == reset_frame) {
            term_dynarec_caches();
            flush_dynarec_caches();
            /* A leaf block (no direct exits) takes RAM cache offset 0 first. */
            assert(block_lookup_address_arm(0x03000040));
            fail_armed = inject && !fail_bytes;
        }
        retro_run();
        if (range_test && !use_interpreter && frame == 1) {
            callers[0] = block_lookup_address_arm(0x03000000);
            callers[1] = block_lookup_address_arm(0x02000000);
            old_target = block_lookup_address_arm(0x03000100);
            assert(arm_iwram_dispatch[0x100 / 4] == (uintptr_t)old_target);
            retro_profile_read(before);
        }
    }
    if (refuse_range_table) {
        unsigned long long after[20];
        retro_profile_read(after);
        assert(refused_range_table && gba_smc_range_drops == 0 && before[17] < after[17]);
    } else if (range_test && !use_interpreter) {
        unsigned long long after[20];
        retro_profile_read(after);
        if (gba_smc_range_drops != 1 || before[17] != after[17])
            fprintf(stderr, "range drops=%u, flushes=%llu -> %llu\n",
                    gba_smc_range_drops, before[17], after[17]);
        assert(gba_smc_range_drops == 1 && before[17] == after[17]);
        extern uint32_t gba_smc_storm[5];
        if (!strcmp(range_test, "stm") || !strcmp(range_test, "push-lr"))
            assert(gba_smc_storm[2] == 0);
        assert(callers[0] == block_lookup_address_arm(0x03000000));
        assert(callers[1] == block_lookup_address_arm(0x02000000));
        assert(arm_iwram_dispatch[0x100 / 4] != (uintptr_t)old_target);
        uint32_t branch;
        memcpy(&branch, old_target, 4);
        assert((branch >> 24) == 0xea);
        const uint8_t *thunk = old_target + 8 + ((int32_t)(branch << 8) >> 6);
        uint32_t pc;
        memcpy(&pc, thunk + 8, 4);
        assert(pc == 0x03000100);
    }
    assert(failed == inject || fail_bytes);
    if (getenv("CHECK_LINKS")) {
        /* Every direct branch from the IWRAM routine into the ROM cache must
         * reach the live bridge entry for its target. */
        extern uint8_t *rom_translation_cache, *rom_translation_ptr;
        uint8_t *bridge = block_lookup_address_arm(0x01800000);
        uint32_t *code = (uint32_t *)block_lookup_address_arm(0x03000000);
        unsigned links = 0;
        for (unsigned i = 0; i < 64; i++) {
            uint32_t word = code[i];
            if ((word & 0xFF000000u) != 0xEA000000u)
                continue;
            uint8_t *target = (uint8_t *)&code[i] + 8 + ((int32_t)(word << 8) >> 6);
            if (target < rom_translation_cache || target >= rom_translation_ptr)
                continue;
            ++links;
            if (target != bridge) {
                fprintf(stderr, "stale RAM link to %p (live bridge %p)\n", (void *)target, (void *)bridge);
                return 9;
            }
        }
        fprintf(stderr, "links=%u\n", links);
        assert(links);
    }
    if (getenv("SAVE_OUT")) {
        FILE *save = fopen(getenv("SAVE_OUT"), "wb");
        assert(save && fwrite(retro_get_memory_data(RETRO_MEMORY_SAVE_RAM), 1, 4, save) == 4 && !fclose(save));
    }
    if (range_test) {
        extern uint8_t vram[];
        const uint16_t expected[] = { 31, 31 };
        assert(!memcmp(vram, expected, sizeof(expected)));
    }
    fprintf(stderr, "injected=%d at region %u\n", failed, (unsigned)failed_pc_region);
    retro_unload_game();
    retro_deinit();
    free(cart);
    return 0;
}
