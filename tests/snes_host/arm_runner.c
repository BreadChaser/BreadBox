/* Static ARMv6K/host frame runner for deterministic instruction & cache profiling. GPL-2.0-or-later. */
#include "libretro.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef BB_ARM_NO_ZLIB
unsigned long crc32(unsigned long crc, const unsigned char *buf, unsigned len)
{
    if (!buf)
        return 0;
    crc = ~crc;
    for (unsigned i = 0; i < len; ++i) {
        crc ^= buf[i];
        for (int b = 0; b < 8; ++b)
            crc = (crc >> 1) ^ (0xEDB88320UL & (0UL - (crc & 1UL)));
    }
    return ~crc;
}
#endif

static unsigned cur_frame = 0;
static unsigned skip_every = 0;
static int do_hash = 0;
static int do_gpu_stats = 0;
static unsigned gpu_stats_warmup = 0;

__attribute__((weak)) void bb_snes_gpu_proto_reset_stats(void);
__attribute__((weak)) void bb_snes_gpu_proto_report(void);
static uint64_t video_hash = UINT64_C(14695981039346656037);
static uint64_t audio_hash = UINT64_C(14695981039346656037);
static size_t audio_frames = 0;

static uint64_t fnv_update(uint64_t h, const void *data, size_t n)
{
    const unsigned char *p = data;
    for (size_t i = 0; i < n; ++i) {
        h ^= p[i];
        h *= UINT64_C(1099511628211);
    }
    return h;
}

static bool env_cb(unsigned cmd, void *data)
{
    if (cmd == RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE) {
        int en = 0x3;
        if (skip_every && (cur_frame % skip_every) == (skip_every - 1))
            en = 0x2; /* skip video, keep audio + game logic */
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

static void video_cb(const void *d, unsigned w, unsigned h, size_t p)
{
    if (!do_hash || !d) return;
    const unsigned char *row = d;
    for (unsigned y = 0; y < h; ++y)
        video_hash = fnv_update(video_hash, row + y * p, (size_t)w * 2);
}
static void audio_cb(int16_t l, int16_t r)
{
    if (!do_hash) return;
    int16_t s[2] = {l, r};
    audio_hash = fnv_update(audio_hash, s, sizeof(s));
    audio_frames += 1;
}
static size_t audio_batch_cb(const int16_t *d, size_t n)
{
    if (do_hash && d && n) {
        audio_hash = fnv_update(audio_hash, d, n * 4);
        audio_frames += n;
    }
    return n;
}
static void input_poll_cb(void) {}
static int16_t input_state_cb(unsigned p, unsigned d, unsigned i, unsigned id) { (void)p; (void)d; (void)i; (void)id; return 0; }

int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: %s <rom.sfc> <frames> [skip_every] [--hash]\n", argv[0]);
        return 2;
    }
    unsigned frames = (unsigned)strtoul(argv[2], NULL, 10);
    for (int a = 3; a < argc; ++a) {
        if (!strcmp(argv[a], "--hash")) do_hash = 1;
        else if (!strcmp(argv[a], "--gpu-stats")) {
            do_gpu_stats = 1;
            if (a + 1 < argc && argv[a + 1][0] >= '0' && argv[a + 1][0] <= '9')
                gpu_stats_warmup = (unsigned)strtoul(argv[++a], NULL, 10);
        } else skip_every = (unsigned)strtoul(argv[a], NULL, 10);
    }
    FILE *f = fopen(argv[1], "rb");
    if (!f) return 2;
    fseek(f, 0, SEEK_END);
    size_t sz = (size_t)ftell(f);
    rewind(f);
    void *buf = malloc(sz);
    if (!buf || fread(buf, 1, sz, f) != sz) return 2;
    fclose(f);

    retro_set_environment(env_cb);
    retro_set_video_refresh(video_cb);
    retro_set_audio_sample(audio_cb);
    retro_set_audio_sample_batch(audio_batch_cb);
    retro_set_input_poll(input_poll_cb);
    retro_set_input_state(input_state_cb);
    retro_init();

    struct retro_game_info gi = {.path = argv[1], .data = buf, .size = sz};
    if (!retro_load_game(&gi)) {
        fprintf(stderr, "retro_load_game failed: %s\n", argv[1]);
        return 1;
    }
    for (cur_frame = 0; cur_frame < frames; ++cur_frame) {
        if (do_gpu_stats && cur_frame == gpu_stats_warmup && bb_snes_gpu_proto_reset_stats)
            bb_snes_gpu_proto_reset_stats();
        retro_run();
    }
    if (do_gpu_stats && bb_snes_gpu_proto_report)
        bb_snes_gpu_proto_report();
    if (do_hash) {
        size_t slen = retro_serialize_size();
        void *sbuf = malloc(slen);
        uint64_t sh = UINT64_C(14695981039346656037);
        if (sbuf && retro_serialize(sbuf, slen))
            sh = fnv_update(sh, sbuf, slen);
        free(sbuf);
        const char *base = strrchr(argv[1], '/');
        base = base ? base + 1 : argv[1];
        printf("%s video=%016llx audio=%016llx samples=%zu state=%016llx state_len=%zu\n",
               base, (unsigned long long)video_hash, (unsigned long long)audio_hash,
               audio_frames, (unsigned long long)sh, slen);
    }
    retro_unload_game();
    retro_deinit();
    free(buf);
    return 0;
}
