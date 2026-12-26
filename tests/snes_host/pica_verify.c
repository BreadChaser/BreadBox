/*
 * Step G0 host per-pixel comparator: software PPU (supafaust.so) vs.
 * PICA200 fixed-pipeline reference rasteriser (supafaust_pica_ref.so).
 * GPL-2.0-or-later.
 */
#include "libretro.h"

#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct core_api {
    void *dl;
    void (*set_env)(retro_environment_t);
    void (*set_video)(retro_video_refresh_t);
    void (*set_audio)(retro_audio_sample_t);
    void (*set_audio_batch)(retro_audio_sample_batch_t);
    void (*set_input_poll)(retro_input_poll_t);
    void (*set_input_state)(retro_input_state_t);
    void (*init)(void);
    void (*deinit)(void);
    bool (*load_game)(const struct retro_game_info *);
    void (*unload_game)(void);
    void (*run)(void);
    void (*get_fb_mask)(uint8_t out_mask[240]);
};

static uint16_t g_fb[2][512 * 480];
static unsigned g_w[2], g_h[2];
static int g_cur = 0;

static bool env_cb(unsigned cmd, void *data)
{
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

static void video_cb(const void *d, unsigned w, unsigned h, size_t pitch)
{
    if (!d || w > 512 || h > 480) return;
    g_w[g_cur] = w;
    g_h[g_cur] = h;
    const uint8_t *src = (const uint8_t *)d;
    for (unsigned y = 0; y < h; y++)
        memcpy(&g_fb[g_cur][y * w], src + y * pitch, w * sizeof(uint16_t));
}

static void audio_cb(int16_t l, int16_t r) { (void)l; (void)r; }
static size_t audio_batch_cb(const int16_t *d, size_t n) { (void)d; return n; }
static void input_poll_cb(void) {}
static int16_t input_state_cb(unsigned p, unsigned d, unsigned i, unsigned id)
{ (void)p; (void)d; (void)i; (void)id; return 0; }

static int load_core(const char *path, struct core_api *c)
{
    memset(c, 0, sizeof(*c));
    c->dl = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!c->dl) { fprintf(stderr, "dlopen %s: %s\n", path, dlerror()); return -1; }
    c->set_env         = dlsym(c->dl, "retro_set_environment");
    c->set_video       = dlsym(c->dl, "retro_set_video_refresh");
    c->set_audio       = dlsym(c->dl, "retro_set_audio_sample");
    c->set_audio_batch = dlsym(c->dl, "retro_set_audio_sample_batch");
    c->set_input_poll  = dlsym(c->dl, "retro_set_input_poll");
    c->set_input_state = dlsym(c->dl, "retro_set_input_state");
    c->init            = dlsym(c->dl, "retro_init");
    c->deinit          = dlsym(c->dl, "retro_deinit");
    c->load_game       = dlsym(c->dl, "retro_load_game");
    c->unload_game     = dlsym(c->dl, "retro_unload_game");
    c->run             = dlsym(c->dl, "retro_run");
    c->get_fb_mask     = dlsym(c->dl, "bb_snes_gpu_get_fb_mask");
    return (c->init && c->load_game && c->run) ? 0 : -1;
}

static void run_core(struct core_api *c, int slot, const char *rom_path,
                     const void *buf, size_t sz, unsigned frames, uint8_t fb_mask[240])
{
    g_cur = slot;
    g_w[slot] = g_h[slot] = 0;
    c->set_env(env_cb);
    c->set_video(video_cb);
    c->set_audio(audio_cb);
    c->set_audio_batch(audio_batch_cb);
    c->set_input_poll(input_poll_cb);
    c->set_input_state(input_state_cb);
    c->init();
    struct retro_game_info gi = { .path = rom_path, .data = buf, .size = sz };
    if (!c->load_game(&gi)) {
        fprintf(stderr, "load_game failed: %s\n", rom_path);
        exit(1);
    }
    for (unsigned f = 0; f < frames; f++)
        c->run();
    if (c->get_fb_mask && fb_mask)
        c->get_fb_mask(fb_mask);
    c->unload_game();
    c->deinit();
}

static const char *fb_reason_name(unsigned code)
{
    switch (code) {
        case 1: return "OPT";
        case 2: return "M7_EXTBG";
        case 3: return "HIRES_512";
        case 4: return "HIRES_CM";
        case 5: return "MID_CGRAM";
        default: return "NONE";
    }
}

int main(int argc, char **argv)
{
    if (argc < 5) {
        fprintf(stderr, "usage: %s <sw.so> <pica_ref.so> <frames> <rom.sfc> [...]\n", argv[0]);
        return 2;
    }
    struct core_api sw, gpu;
    if (load_core(argv[1], &sw) || load_core(argv[2], &gpu))
        return 2;
    unsigned frames = (unsigned)strtoul(argv[3], NULL, 10);

    for (int a = 4; a < argc; a++) {
        FILE *f = fopen(argv[a], "rb");
        if (!f) { perror(argv[a]); return 2; }
        fseek(f, 0, SEEK_END);
        size_t sz = (size_t)ftell(f);
        rewind(f);
        void *buf = malloc(sz);
        if (!buf || fread(buf, 1, sz, f) != sz) return 2;
        fclose(f);

        uint8_t fb_mask[240];
        memset(fb_mask, 0, sizeof(fb_mask));
        run_core(&sw,  0, argv[a], buf, sz, frames, NULL);
        run_core(&gpu, 1, argv[a], buf, sz, frames, fb_mask);
        free(buf);

        const char *base = strrchr(argv[a], '/');
        base = base ? base + 1 : argv[a];

        unsigned sw_w = g_w[0], sw_h = g_h[0];
        unsigned lines = sw_h < 224 ? sw_h : 224;
        unsigned fb_lines = 0, fb_reason = 0;
        for (unsigned y = 0; y < lines; y++) {
            if (fb_mask[y]) {
                fb_lines++;
                if (!fb_reason) fb_reason = fb_mask[y];
            }
        }

        unsigned gpu_px = 0, exact_px = 0, off1_1ch = 0, off1_multi = 0, worse_px = 0;
        int first_x = -1, first_y = -1;
        uint16_t first_sw = 0, first_gpu = 0;

        if (sw_w == 256 && g_w[1] == 256) {
            for (unsigned y = 0; y < lines; y++) {
                if (fb_mask[y]) continue;
                for (unsigned x = 0; x < 256; x++) {
                    uint16_t a16 = g_fb[0][y * 256 + x];
                    uint16_t b16 = g_fb[1][y * 256 + x];
                    gpu_px++;
                    if (a16 == b16) {
                        exact_px++;
                        continue;
                    }
                    int dr = abs((int)(a16 >> 11) - (int)(b16 >> 11));
                    int dg = abs((int)((a16 >> 5) & 63) - (int)((b16 >> 5) & 63));
                    int db = abs((int)(a16 & 31) - (int)(b16 & 31));
                    int mx = dr > dg ? (dr > db ? dr : db) : (dg > db ? dg : db);
                    if (mx == 1 && (dr + dg + db) == 1)
                        off1_1ch++;
                    else if (mx == 1)
                        off1_multi++;
                    else {
                        worse_px++;
                        if (first_x < 0) {
                            first_x = (int)x; first_y = (int)y;
                            first_sw = a16; first_gpu = b16;
                        }
                    }
                }
            }
        } else if (fb_lines < lines) {
            /* Dimension mismatch on non-fallback lines (e.g. 512px hires) */
            fb_lines = lines;
            if (!fb_reason) fb_reason = 3;
        }

        printf("%-26s sw=%ux%u gpu_lines=%3u fb_lines=%3u(%5.1f%% %-9s) "
               "px=%5u exact=%5u(%5.1f%%) off1_1ch=%5u off1_m=%5u worse=%5u",
               base, sw_w, sw_h, lines - fb_lines, fb_lines,
               lines ? (100.0 * fb_lines / lines) : 0.0, fb_reason_name(fb_reason),
               gpu_px, exact_px, gpu_px ? (100.0 * exact_px / gpu_px) : 100.0,
               off1_1ch, off1_multi, worse_px);
        if (first_x >= 0)
            printf(" [first@(%d,%d) sw=%04x gpu=%04x]", first_x, first_y, first_sw, first_gpu);
        printf("\n");
    }
    return 0;
}
