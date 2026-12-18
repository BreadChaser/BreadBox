/* Headless libretro timing and output probe. GPL-2.0-or-later. */
#define _POSIX_C_SOURCE 200809L
#include "libretro.h"
#include "../../systems/common/retro_state.h"

#include <dlfcn.h>
#include <errno.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <time.h>
#include <zlib.h>

static const uint64_t offset_basis = UINT64_C(14695981039346656037);
static const uint64_t fnv_prime = UINT64_C(1099511628211);
static uint64_t audio_hash = UINT64_C(14695981039346656037);
static size_t samples, nonzero;
static FILE *pcm;
static unsigned width, height, untouched_loads, core_faults;
static enum retro_pixel_format pixel_format = RETRO_PIXEL_FORMAT_0RGB1555;
static unsigned char picture[512 * 512 * 4];

static void fail(const char *message)
{
    fprintf(stderr, "%s\n", message);
    exit(EXIT_FAILURE);
}

static void core_log(enum retro_log_level level, const char *format, ...)
{
    if (level < RETRO_LOG_WARN)
        return;
    va_list args;
    va_start(args, format);
    vfprintf(stderr, format, args);
    va_end(args);
}

static struct {
    char key[128], value[256];
} options[128];
static size_t option_count;

static bool environment(unsigned command, void *data)
{
    switch (command) {
    case RETRO_ENVIRONMENT_SET_MESSAGE:
    case RETRO_ENVIRONMENT_SHUTDOWN:
        ++core_faults;
        return true;
    case BB_RETRO_STATE_UNTOUCHED:
        ++untouched_loads;
        return true;
    case RETRO_ENVIRONMENT_SET_VARIABLES: {
        const struct retro_variable *option = data;
        option_count = 0;
        for (; option && option->key && option_count < 128; ++option) {
            const char *value = option->value ? strchr(option->value, ';') : NULL;
            if (!value)
                continue;
            ++value;
            value += strspn(value, " ");
            size_t length = strcspn(value, "|");
            if (strlen(option->key) >= sizeof(options[0].key) || length >= sizeof(options[0].value))
                continue;
            strcpy(options[option_count].key, option->key);
            memcpy(options[option_count].value, value, length);
            options[option_count].value[length] = '\0';
            ++option_count;
        }
        return true;
    }
    case RETRO_ENVIRONMENT_GET_VARIABLE: {
        struct retro_variable *request = data;
        request->value = NULL;
        if (!strcmp(request->key, "supafaust_thread_affinity_emu") ||
            !strcmp(request->key, "supafaust_thread_affinity_ppu")) {
            request->value = "0x0";
            return true;
        }
        for (size_t i = 0; i < option_count; ++i)
            if (!strcmp(options[i].key, request->key)) {
                request->value = options[i].value;
                return true;
            }
        return false;
    }
    case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
    case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
        *(const char **)data = ".";
        return true;
    case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS:
        return true;
    case RETRO_ENVIRONMENT_GET_LANGUAGE:
        *(unsigned *)data = RETRO_LANGUAGE_ENGLISH;
        return true;
    case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
        *(unsigned *)data = 0;
        return true;
    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
        *(bool *)data = false;
        return true;
    case RETRO_ENVIRONMENT_GET_CAN_DUPE:
        *(bool *)data = true;
        return true;
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
        pixel_format = *(enum retro_pixel_format *)data;
        return pixel_format == RETRO_PIXEL_FORMAT_XRGB8888 ||
               pixel_format == RETRO_PIXEL_FORMAT_RGB565 ||
               pixel_format == RETRO_PIXEL_FORMAT_0RGB1555;
    case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
        ((struct retro_log_callback *)data)->log = core_log;
        return true;
    default:
        return false;
    }
}

static unsigned pixel_bytes(void)
{
    return pixel_format == RETRO_PIXEL_FORMAT_XRGB8888 ? 4 : 2;
}

static void video(const void *data, unsigned w, unsigned h, size_t pitch)
{
    if (!data)
        return;
    size_t row_size = w * pixel_bytes();
    if (!w || w > 512 || !h || h > 512 || row_size > pitch)
        fail("Unexpected video dimensions");
    for (unsigned y = 0; y < h; ++y)
        memcpy(picture + y * row_size, (const unsigned char *)data + y * pitch, row_size);
    width = w;
    height = h;
}

static void audio(int16_t left, int16_t right)
{
    uint16_t stereo[] = {(uint16_t)left, (uint16_t)right};
    for (unsigned i = 0; i < 2; ++i) {
        audio_hash = (audio_hash ^ (stereo[i] & 0xff)) * fnv_prime;
        audio_hash = (audio_hash ^ (stereo[i] >> 8)) * fnv_prime;
    }
    nonzero += (left != 0) + (right != 0);
    if (pcm && fwrite(stereo, sizeof(*stereo), 2, pcm) != 2)
        fail("Could not write captured PCM");
    ++samples;
}

static size_t audio_batch(const int16_t *data, size_t frames)
{
    for (size_t i = 0; i < frames; ++i)
        audio(data[i * 2], data[i * 2 + 1]);
    return frames;
}

static void poll_input(void) {}

static int16_t input(unsigned port, unsigned device, unsigned index, unsigned id)
{
    (void)port;
    (void)device;
    (void)index;
    (void)id;
    return 0;
}

static uint64_t picture_checksum(void)
{
    uint64_t hash = offset_basis;
    size_t length = (size_t)width * height * pixel_bytes();
    for (size_t i = 0; i < length; ++i)
        hash = (hash ^ picture[i]) * fnv_prime;
    return hash;
}

static uint64_t ns(void)
{
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now))
        fail("Could not read the monotonic clock");
    return (uint64_t)now.tv_sec * 1000000000 + now.tv_nsec;
}

static void *symbol(void *core, const char *name)
{
    void *entry = dlsym(core, name);
    if (!entry)
        fail(dlerror());
    return entry;
}

#define ENTRY(core, name) __typeof__(&name) call_##name = (__typeof__(&name))symbol(core, #name)

#include "cheat_checks.h"

static void *read_rom(const char *path, size_t *size)
{
    FILE *file = fopen(path, "rb");
    if (!file || fseek(file, 0, SEEK_END))
        fail("Could not open the ROM");
    long length = ftell(file);
    if (length <= 0 || length > 8 * 1024 * 1024 + 512 || fseek(file, 0, SEEK_SET))
        fail("ROM size must be between 1 byte and 8 MiB plus a copier header");
    void *data = malloc((size_t)length);
    if (!data || fread(data, 1, (size_t)length, file) != (size_t)length || fclose(file))
        fail("Could not read the ROM");
    *size = (size_t)length;
    return data;
}

int main(int argc, char **argv)
{
    if (argc != 4)
        fail("Usage: snes-probe CORE.so ROM.sfc FRAMES");
    char *end;
    errno = 0;
    unsigned long frames = strtoul(argv[3], &end, 10);
    if (errno || *end || !frames || frames > 1000000)
        fail("Frame count must be between 1 and 1000000");

    void *core = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!core)
        fail(dlerror());
    ENTRY(core, retro_api_version);
    ENTRY(core, retro_set_environment);
    ENTRY(core, retro_set_video_refresh);
    ENTRY(core, retro_set_audio_sample);
    ENTRY(core, retro_set_audio_sample_batch);
    ENTRY(core, retro_set_input_poll);
    ENTRY(core, retro_set_input_state);
    ENTRY(core, retro_init);
    ENTRY(core, retro_load_game);
    ENTRY(core, retro_get_system_av_info);
    ENTRY(core, retro_run);
    ENTRY(core, retro_serialize_size);
    ENTRY(core, retro_serialize);
    ENTRY(core, retro_unload_game);
    ENTRY(core, retro_deinit);

    if (call_retro_api_version() != RETRO_API_VERSION)
        fail("Incompatible libretro API version");
    call_retro_set_environment(environment);
    call_retro_set_video_refresh(video);
    call_retro_set_audio_sample(audio);
    call_retro_set_audio_sample_batch(audio_batch);
    call_retro_set_input_poll(poll_input);
    call_retro_set_input_state(input);
    call_retro_init();
    if (getenv("SNES_SAVE_REPLAY")) {
        unsigned char sentinel = 0xa5;
        if (call_retro_serialize(&sentinel, 0) || sentinel != 0xa5)
            fail("The core tried to save without a loaded game");
    }

    struct retro_game_info game = {.path = argv[2]};
    void *rom = read_rom(game.path, &game.size);
    game.data = rom;
    if (!call_retro_load_game(&game))
        fail("Core rejected the ROM");
    struct retro_system_av_info av = {0};
    call_retro_get_system_av_info(&av);
    const char *capture = getenv("SNES_CAPTURE");
    char path[4096];
    if (capture) {
        snprintf(path, sizeof(path), "%s.pcm", capture);
        pcm = fopen(path, "wb");
        if (!pcm)
            fail("Could not open PCM capture");
    }
    uint64_t start = ns();
    for (unsigned long i = 0; i < frames; ++i)
        call_retro_run();
    uint64_t elapsed = ns() - start;
    if (!width || !height || !samples)
        fail("Core did not produce both picture and sound");

    if (pcm && fclose(pcm))
        fail("Could not close PCM capture");
    pcm = NULL;
    if (capture) {
        snprintf(path, sizeof(path), "%s.ppm", capture);
        FILE *ppm = fopen(path, "wb");
        if (!ppm)
            fail("Could not open image capture");
        fprintf(ppm, "P6\n%u %u\n255\n", width, height);
        for (size_t i = 0; i < (size_t)width * height; ++i) {
            const unsigned char *p = picture + i * pixel_bytes();
            unsigned char rgb[3];
            const unsigned v = p[0] | p[1] << 8;
            if (pixel_format == RETRO_PIXEL_FORMAT_XRGB8888) {
                rgb[0] = p[2]; rgb[1] = p[1]; rgb[2] = p[0];
            } else {
                rgb[0] = (v >> (pixel_format == RETRO_PIXEL_FORMAT_RGB565 ? 11 : 10) & 31) << 3;
                rgb[1] = (v >> (pixel_format == RETRO_PIXEL_FORMAT_RGB565 ? 6 : 5) & 31) << 3;
                rgb[2] = (v & 31) << 3;
            }
            if (fwrite(rgb, sizeof(rgb), 1, ppm) != 1)
                fail("Could not write image capture");
        }
        if (fclose(ppm))
            fail("Could not close image capture");
    }
    uint64_t video_hash = picture_checksum();
    struct rusage usage;
    if (getrusage(RUSAGE_SELF, &usage))
        fail("Could not read peak resident memory");
    printf("frames=%lu ms/frame=%.3f video=%ux%u format=%d fnv64=%016" PRIx64
           " audio_frames=%zu fnv64=%016" PRIx64
           " fps=%.6f audio_hz=%.3f state_bytes=%zu peak_rss_kib=%ld audio_nonzero=%zu\n",
           frames, (double)elapsed / frames / 1000000.0, width, height, (int)pixel_format,
           video_hash, samples, audio_hash, av.timing.fps, av.timing.sample_rate,
           call_retro_serialize_size(), usage.ru_maxrss, nonzero);
    if (getenv("SNES_SAVE_REPLAY")) {
        ENTRY(core, retro_reset);
        ENTRY(core, retro_unserialize);
        size_t length = call_retro_serialize_size();
        unsigned char *state = malloc(length), *damaged = calloc(1, length);
        unsigned char *live = malloc(length), *after = malloc(length);
        if (!length || !state || !damaged || !live || !after || !call_retro_serialize(state, length))
            fail("Could not save state");
        call_retro_run();
        if (!call_retro_serialize(live, length) || !memcmp(live, state, length))
            fail("The live game did not advance beyond the saved state");
        if (call_retro_unserialize(state, length - 1))
            fail("Core accepted a truncated state");
        if (call_retro_unserialize(damaged, length))
            fail("Core accepted an all-zero state of the correct size");
        memcpy(damaged, state, length);
        static const unsigned char canary[] = {0x42, 0xa3, 0x10, 0x87, 0xbc, 0x6d, 0xf2, 0x79};
        size_t section = length - sizeof(canary);
        while (section && memcmp(damaged + section, canary, sizeof(canary)))
            --section;
        if (section < length / 2)
            fail("Could not find a late save-state section");
        damaged[section] ^= 1;
        if (call_retro_unserialize(damaged, length) || untouched_loads != 2)
            fail("Core accepted a damaged late section or did not report a clean refusal");
        if (!call_retro_serialize(after, length) || memcmp(live, after, length))
            fail("Rejecting a damaged state changed the live state");
        puts("corrupt same-size states refused with live state intact");
        audio_hash = offset_basis;
        uint64_t expected[4];
        for (unsigned i = 0; i < 4; ++i) {
            call_retro_run();
            expected[i] = picture_checksum();
        }
        uint64_t expected_audio = audio_hash;
        call_retro_reset();
        if (!call_retro_unserialize(live, length))
            fail("Could not reload the state");
        audio_hash = offset_basis;
        for (unsigned i = 0; i < 4; ++i) {
            call_retro_run();
            if (picture_checksum() != expected[i])
                fail("Picture changed after replaying the saved state");
        }
        if (audio_hash != expected_audio)
            fail("Audio changed after replaying the saved state");
        puts("state replay passed after reset (four frames)");
        /* A correct seal must not hide a deferred parser error. The parser
         * has already loaded earlier sections, so this is a partial failure. */
        size_t checksum_at = length - sizeof(uint32_t);
        uint32_t checksum = crc32(0, damaged, checksum_at);
        for (unsigned i = 0; i < sizeof(checksum); ++i)
            damaged[checksum_at + i] = (unsigned char)(checksum >> (i * 8));
        if (call_retro_unserialize(damaged, length) || untouched_loads != 2)
            fail("A sealed state with a bad canary did not report a partial restore");
        puts("sealed state with a bad canary refused");
        free(after);
        free(live);
        free(damaged);
        free(state);
    }
    if (getenv("SNES_CHEAT_TEST")) {
        ENTRY(core, retro_unserialize);
        ENTRY(core, retro_reset);
        ENTRY(core, retro_cheat_reset);
        ENTRY(core, retro_cheat_set);
        size_t length = call_retro_serialize_size();
        unsigned char *base = malloc(length), *plain = malloc(length), *patched = malloc(length), *again = malloc(length);
        if (!length || !base || !plain || !patched || !again || !call_retro_serialize(base, length))
            fail("Could not save the cheat test state");
        /* One frame from the same state, with each cheat condition; WRAM is part of the state. */
        #define CHEAT_FRAME(out) do { \
            if (!call_retro_unserialize(base, length)) fail("Could not load the cheat test state"); \
            call_retro_run(); \
            if (!call_retro_serialize(out, length)) fail("Could not save the cheat test frame"); } while (0)
        call_retro_cheat_reset();
        CHEAT_FRAME(plain);
        call_retro_cheat_set(0, true, "7E0100:5A");    /* Pro Action Replay: WRAM 7E0100 = 5A */
        CHEAT_FRAME(patched);
        if (!memcmp(plain, patched, length))
            fail("A Pro Action Replay cheat changed nothing");
        call_retro_cheat_set(0, false, "7E0100:5A");
        CHEAT_FRAME(again);
        if (memcmp(plain, again, length))
            fail("A switched-off cheat still changed the game");
        call_retro_cheat_set(0, true, "not a code");
        CHEAT_FRAME(again);
        if (memcmp(plain, again, length))
            fail("A malformed cheat changed the game");
        call_retro_cheat_set(0, true, "7E0100:5A");
        call_retro_cheat_set(1, true, "xx");
        CHEAT_FRAME(again);
        if (memcmp(patched, again, length))
            fail("A malformed second cheat disturbed the first");
        call_retro_cheat_reset();
        CHEAT_FRAME(again);
        if (memcmp(plain, again, length))
            fail("Clearing the cheats did not restore the game");
        #undef CHEAT_FRAME
        /* The tone fixture loads red from operand $008017 on boot. */
        call_retro_cheat_set(0, true, "DD6F-DFAD");
        call_retro_reset();
        call_retro_run();
        if (picture_checksum() == video_hash)
            fail("Game Genie did not replace the ROM byte");
        call_retro_cheat_reset();
        call_retro_reset();
        call_retro_run();
        if (picture_checksum() != video_hash)
            fail("Clearing Game Genie did not restore the ROM byte");
        puts("SNES cheats: apply, switch off, reject malformed, clear");
        free(again); free(patched); free(plain); free(base);
    }
    const char *cheat_regression = getenv("SNES_CHEAT_REGRESSION");
    if (cheat_regression && !strcmp(cheat_regression, "unload"))
        check_cheat_unload(core, &game);
    else {
        if (cheat_regression)
            check_cheat_regression(core, cheat_regression);
        call_retro_unload_game();
    }
    call_retro_deinit();
    free(rom);
    dlclose(core);
    return EXIT_SUCCESS;
}
