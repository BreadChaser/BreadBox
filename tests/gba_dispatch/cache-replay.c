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
static bool exercise_capacity;
static bool exercise_mismatch;
/* The heap refuses the full pool (fragmented) or every pool size (no room). */
static bool exercise_fragmented;
static bool exercise_no_room;
extern unsigned gba_reuse_verify_hits[2];
extern unsigned gba_reuse_verify_active_flushes;
extern bool gba_reuse_verify_corrupt_next, gba_smc_range_force_flush;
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
    if (exercise_capacity && frame >= 70 && frame < 73)
        mask |= 1u << RETRO_DEVICE_ID_JOYPAD_L;
    if (exercise_reuse && !exercise_mismatch && frame >= (exercise_capacity ? 84u : 70u))
        mask |= 1u << RETRO_DEVICE_ID_JOYPAD_B;
    if (id == RETRO_DEVICE_ID_JOYPAD_MASK)
        return mask;
    return id < 16 && ((mask >> id) & 1);
}

int main(int argc, char **argv)
{
    assert(argc == 4 || argc == 5);
    exercise_reuse = argc == 5;
    /* Exercise adaptive reuse's full-flush thresholds even while scalar
     * range invalidation saves the normal workload's full flushes. */
    gba_smc_range_force_flush = exercise_reuse;
    exercise_capacity = exercise_reuse && strcmp(argv[4], "capacity") == 0;
    exercise_mismatch = exercise_reuse && strcmp(argv[4], "mismatch") == 0;
    exercise_fragmented = exercise_reuse && strcmp(argv[4], "fragmented") == 0;
    exercise_no_room = exercise_reuse && strcmp(argv[4], "no-room") == 0;
    if (exercise_fragmented)
        gba_reuse_verify_refuse_above = 600 * 1024;
    if (exercise_no_room)
        gba_reuse_verify_refuse_above = 300 * 1024;
    /* Hits counted at the end of the frame that held the first active
     * capacity flush; later hits are reuse after the overflow. */
    unsigned hits_at_capacity = 0;
    bool capacity_seen = false;
    FILE *file = fopen(argv[1], "rb");
    assert(file && fseek(file, 0, SEEK_END) == 0);
    long length = ftell(file);
    assert(length >= 192 && fseek(file, 0, SEEK_SET) == 0);
    unsigned char *cart = malloc(length);
    assert(cart && fread(cart, 1, length, file) == (size_t)length);
    assert(fclose(file) == 0);
    transcript = fopen(argv[3], "wb");
    assert(transcript);

    /* Supply the released identity to exercise its real policy with a
     * synthetic program. Zero selects the production default. */
    gba_smc_config(23, cart, strtoul(argv[2], NULL, 16));
    retro_set_environment(environment);
    retro_set_video_refresh(video);
    retro_set_audio_sample_batch(audio);
    retro_set_audio_sample(sample);
    retro_set_input_poll(poll);
    retro_set_input_state(input);
    retro_init();
    struct retro_game_info game = { .path = argv[1], .data = cart, .size = length };
    assert(retro_load_game(&game) && dynarec_enable);

    size_t state_bytes = retro_serialize_size();
    void *state = malloc(state_bytes);
    assert(state_bytes && state);
    unsigned total = exercise_reuse ? 480 : 16;
    for (frame = 0; frame < total; ++frame) {
        retro_run();
        if (exercise_no_room && frame == 69) {
            assert(!gba_reuse_verify_active());
            assert(!gba_reuse_verify_hits[0] && !gba_reuse_verify_hits[1]);
            puts("Native reuse stayed off without room for its smallest pool");
        }
        if (exercise_reuse && !exercise_no_room && frame == 69) {
            assert(gba_reuse_verify_active());
            assert(gba_reuse_verify_budget() == (exercise_fragmented ? 512u : 640u) * 1024);
            if (exercise_fragmented)
                puts("Native reuse fell back to a 512 KiB pool");
            assert(gba_reuse_verify_hits[0] && gba_reuse_verify_hits[1]);
            assert(gba_reuse_verify_active_flushes == 0);
            if (exercise_mismatch)
                gba_reuse_verify_corrupt_next = true;
        }
        if (exercise_capacity && !capacity_seen && gba_reuse_verify_active_flushes > 0) {
            capacity_seen = true;
            hits_at_capacity = gba_reuse_verify_hits[0] + gba_reuse_verify_hits[1];
        }
        if (exercise_capacity && frame == 83) {
            assert(gba_reuse_verify_active());
            assert(capacity_seen);
            assert(gba_reuse_verify_hits[0] + gba_reuse_verify_hits[1] > hits_at_capacity);
            puts("Native reuse stayed active across a RAM capacity flush");
        }
        if (frame % 4 == 3) {
            assert(retro_serialize(state, state_bytes));
            record(state, 1, state_bytes);
        }
    }
    assert(!exercise_mismatch);
    assert(pictures == frame && picture_changed && audio_pairs > 0 && nonzero_samples > 0);
    assert(!gba_reuse_verify_active());
    if (exercise_reuse) {
        /* Restart the same ROM and confirm that successful state load clears
         * every retained block and restarts the measurement window. */
        retro_reset();
        for (frame = 0; frame < 68; ++frame)
            retro_run();
        assert(gba_reuse_verify_active() == !exercise_no_room);
        assert(retro_serialize(state, state_bytes));
        assert(retro_unserialize(state, state_bytes));
        assert(!gba_reuse_verify_active());
        if (!exercise_no_room)
            puts("Native ARM and Thumb reuse matched emitted bytes and relinked exits");
    }
    unsigned long long profile[20];
    retro_profile_read(profile);
    printf("%u %llu\n", gba_ram_cache_capacity, profile[RAM_FLUSHES]);
    assert(fclose(transcript) == 0);
    retro_unload_game();
    retro_deinit();
    free(state);
    free(cart);
    return 0;
}
