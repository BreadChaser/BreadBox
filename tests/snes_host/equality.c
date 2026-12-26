/* Bit-for-bit per-frame video, PCM, and save-state equality probe. GPL-2.0-or-later. */
#define _POSIX_C_SOURCE 200809L
#include "libretro.h"

#include <dlfcn.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t fnv_update(uint64_t h, const void *data, size_t n)
{
    const unsigned char *p = data;
    for (size_t i = 0; i < n; ++i) {
        h ^= p[i];
        h *= UINT64_C(1099511628211);
    }
    return h;
}

static uint64_t video_hash, audio_hash;
static size_t audio_frames;
static unsigned skip_every = 0, cur_frame = 0;

static bool env_cb(unsigned cmd, void *data)
{
    if (cmd == RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE) {
        int en = 0x3;
        if (skip_every && (cur_frame % skip_every) == (skip_every - 1))
            en = 0x2;
        *(int *)data = en;
        return true;
    }
    if (cmd == RETRO_ENVIRONMENT_GET_VARIABLE) {
        struct retro_variable *v = data;
        if (!strcmp(v->key, "supafaust_renderer")) { v->value = "st"; return true; }
        if (!strcmp(v->key, "supafaust_thread_affinity_emu") ||
            !strcmp(v->key, "supafaust_thread_affinity_ppu")) { v->value = "0x0"; return true; }
        v->value = NULL;
        return false;
    }
    if (cmd == RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY ||
        cmd == RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY) {
        *(const char **)data = ".";
        return true;
    }
    if (cmd == RETRO_ENVIRONMENT_SET_PIXEL_FORMAT ||
        cmd == RETRO_ENVIRONMENT_GET_INPUT_BITMASKS)
        return true;
    if (cmd == RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION) {
        *(unsigned *)data = 1;
        return true;
    }
    return false;
}

static void video_cb(const void *data, unsigned width, unsigned height, size_t pitch)
{
    if (!data)
        return;
    const unsigned char *row = data;
    for (unsigned y = 0; y < height; ++y)
        video_hash = fnv_update(video_hash, row + y * pitch, (size_t)width * 2);
}

static void audio_cb(int16_t left, int16_t right)
{
    int16_t pair[2] = {left, right};
    audio_hash = fnv_update(audio_hash, pair, sizeof(pair));
    ++audio_frames;
}

static size_t audio_batch_cb(const int16_t *data, size_t frames)
{
    audio_hash = fnv_update(audio_hash, data, frames * 2 * sizeof(int16_t));
    audio_frames += frames;
    return frames;
}

static void input_poll_cb(void) {}
static int16_t input_state_cb(unsigned p, unsigned d, unsigned i, unsigned id)
{
    (void)p; (void)d; (void)i; (void)id;
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 4) {
        fprintf(stderr, "usage: %s <supafaust.so> <frames> <rom>...\n", argv[0]);
        return 2;
    }
    unsigned frames = (unsigned)strtoul(argv[2], NULL, 10);
    void *h = dlopen(argv[1], RTLD_NOW);
    if (!h) {
        fprintf(stderr, "%s\n", dlerror());
        return 1;
    }
    void (*r_init)(void) = dlsym(h, "retro_init");
    void (*r_deinit)(void) = dlsym(h, "retro_deinit");
    void (*r_set_env)(retro_environment_t) = dlsym(h, "retro_set_environment");
    void (*r_set_vid)(retro_video_refresh_t) = dlsym(h, "retro_set_video_refresh");
    void (*r_set_aud)(retro_audio_sample_t) = dlsym(h, "retro_set_audio_sample");
    void (*r_set_audb)(retro_audio_sample_batch_t) = dlsym(h, "retro_set_audio_sample_batch");
    void (*r_set_inpp)(retro_input_poll_t) = dlsym(h, "retro_set_input_poll");
    void (*r_set_inps)(retro_input_state_t) = dlsym(h, "retro_set_input_state");
    bool (*r_load)(const struct retro_game_info *) = dlsym(h, "retro_load_game");
    void (*r_unload)(void) = dlsym(h, "retro_unload_game");
    void (*r_run)(void) = dlsym(h, "retro_run");
    size_t (*r_ss)(void) = dlsym(h, "retro_serialize_size");
    bool (*r_ser)(void *, size_t) = dlsym(h, "retro_serialize");

    r_set_env(env_cb);
    r_set_vid(video_cb);
    r_set_aud(audio_cb);
    r_set_audb(audio_batch_cb);
    r_set_inpp(input_poll_cb);
    r_set_inps(input_state_cb);
    r_init();

    const char *skip_env = getenv("SNES_SKIP_EVERY");
    if (skip_env && *skip_env)
        skip_every = (unsigned)strtoul(skip_env, NULL, 10);

    for (int i = 3; i < argc; ++i) {
        FILE *f = fopen(argv[i], "rb");
        if (!f) return 2;
        fseek(f, 0, SEEK_END);
        size_t sz = (size_t)ftell(f);
        rewind(f);
        void *buf = malloc(sz);
        if (!buf || fread(buf, 1, sz, f) != sz) return 2;
        fclose(f);

        video_hash = UINT64_C(14695981039346656037);
        audio_hash = UINT64_C(14695981039346656037);
        audio_frames = 0;

        struct retro_game_info gi = {.path = argv[i], .data = buf, .size = sz};
        if (!r_load(&gi)) {
            fprintf(stderr, "load failed: %s\n", argv[i]);
            return 1;
        }
        for (cur_frame = 0; cur_frame < frames; ++cur_frame)
            r_run();
        size_t ss = r_ss();
        void *state = malloc(ss);
        if (!state || !r_ser(state, ss)) {
            fprintf(stderr, "serialize failed: %s\n", argv[i]);
            return 1;
        }
        uint64_t state_hash = fnv_update(UINT64_C(14695981039346656037), state, ss);
        free(state);
        r_unload();
        free(buf);

        const char *name = strrchr(argv[i], '/');
        printf("%s video=%016" PRIx64 " audio=%016" PRIx64 " samples=%zu state=%016" PRIx64 " state_len=%zu\n",
               name ? name + 1 : argv[i], video_hash, audio_hash, audio_frames, state_hash, ss);
    }
    r_deinit();
    return 0;
}
