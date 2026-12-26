/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <libretro.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

extern unsigned int reg[64], cpu_ticks, frame_counter;
extern int dynarec_enable;
extern unsigned char iwram[];
extern unsigned char *block_lookup_address_arm(unsigned pc);
extern unsigned char *block_lookup_address_thumb(unsigned pc);

time_t time(time_t *out)
{
    time_t fixed = 1700000000;
    if (out)
        *out = fixed;
    return fixed;
}

static bool env(unsigned cmd, void *data)
{
    switch (cmd) {
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
        return *(enum retro_pixel_format *)data == RETRO_PIXEL_FORMAT_RGB565;
    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
        *(bool *)data = false;
        return true;
    case RETRO_ENVIRONMENT_GET_VARIABLE: {
        struct retro_variable *v = data;
        v->value = NULL;
        if (!strcmp(v->key, "gpsp_drc")) v->value = "enabled";
        if (!strcmp(v->key, "gpsp_bios")) v->value = "builtin";
        if (!strcmp(v->key, "gpsp_boot_mode")) v->value = "game";
        if (!strcmp(v->key, "gpsp_frameskip")) v->value = "disabled";
        return v->value != NULL;
    }
    default:
        return false;
    }
}

static void video(const void *p, unsigned w, unsigned h, size_t pitch) {}
static size_t audio(const int16_t *p, size_t pairs) { return pairs; }
static void poll(void) {}
static int16_t input(unsigned p, unsigned d, unsigned i, unsigned id) { return 0; }

int main(int argc, char **argv)
{
    assert(argc == 3);
    unsigned char image[4096];
    FILE *file = fopen(argv[1], "rb");
    assert(file);
    size_t size = fread(image, 1, sizeof(image), file);
    fclose(file);
    struct retro_game_info game = {.path = argv[1], .data = image, .size = size};
    retro_set_environment(env);
    retro_set_video_refresh(video);
    retro_set_audio_sample_batch(audio);
    retro_set_input_poll(poll);
    retro_set_input_state(input);
    retro_init();
    assert(retro_load_game(&game) && dynarec_enable);

    FILE *report = fopen(argv[2], "wb");
    assert(report);
    for (unsigned thumb = 0; thumb < 2; thumb++) {
        retro_reset();
        const uint32_t instruction = thumb ? 0x0000e7fe : 0xeafffffe;
        const uint32_t pc = 0x03000000;
        memcpy(iwram + 0x8000, &instruction, sizeof(instruction));
        reg[15] = pc;
        reg[16] = 0xa000001f | (thumb << 5);
        const unsigned char *entry = thumb ? block_lookup_address_thumb(pc) : block_lookup_address_arm(pc);
        assert(entry);
        uint32_t first;
        memcpy(&first, entry, sizeof(first));
        assert((first == 0xe1a00fcc) == !!BB_GBA_TRIAL_IDLE); /* MOV r0, r12, ASR #31 */
        retro_run();
        retro_run();
        assert(reg[15] == pc && reg[16] == (0xa000001f | (thumb << 5)) && frame_counter == 2);
        fprintf(report, "%u %08x %08x %u\n", thumb, reg[15], reg[16], cpu_ticks);
    }
    fclose(report);
    retro_unload_game();
    retro_deinit();
}
