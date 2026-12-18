/* GPL-2.0-or-later. Use the same scheduler clock observed by the cartridge
 * trace, sampling on the first halt before the sleeping CPU adds more time. */
#include <libretro.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern uint32_t reg[], cpu_ticks, execute_cycles;
extern int dynarec_enable;
extern uint8_t write_io_register16(uint32_t address, uint32_t value);
extern uint32_t __real_update_gba(int remaining);

static const char *engine;
static uint32_t halted_at;

uint32_t __wrap_update_gba(int remaining)
{
    if (reg[18] == 1 && !halted_at) {
        halted_at = cpu_ticks + execute_cycles - remaining;
        return 0x80000000;
    }
    return __real_update_gba(remaining);
}

static bool environment(unsigned cmd, void *data)
{
    switch (cmd) {
    case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
        return *(enum retro_pixel_format *)data == RETRO_PIXEL_FORMAT_RGB565;
    case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
        *(bool *)data = false;
        return true;
    case RETRO_ENVIRONMENT_GET_VARIABLE: {
        struct retro_variable *var = data;
        if (!strcmp(var->key, "gpsp_drc")) var->value = engine;
        else if (!strcmp(var->key, "gpsp_bios")) var->value = "builtin";
        else if (!strcmp(var->key, "gpsp_boot_mode")) var->value = "game";
        else return false;
        return true;
    }
    default:
        return false;
    }
}

static void video(const void *data, unsigned width, unsigned height, size_t pitch)
{
    (void)data; (void)width; (void)height; (void)pitch;
}

static size_t audio(const int16_t *samples, size_t count)
{
    (void)samples;
    return count;
}

static void poll(void) {}

static int16_t input(unsigned port, unsigned device, unsigned index, unsigned id)
{
    (void)port; (void)device; (void)index; (void)id;
    return 0;
}

static void measure(uint32_t address, unsigned operation, int wait, void *state, size_t size)
{
    retro_reset();
    uint32_t *ram = retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
    ram[0] = address;
    ram[1] = operation;
    if (wait >= 0) write_io_register16(0x04000204, wait);
    if (state) {
        if (!retro_serialize(state, size)) exit(2);
        write_io_register16(0x04000204, 1);
        if (!retro_unserialize(state, size)) exit(2);
    }
    halted_at = 0;
    for (unsigned frame = 0; frame < 3 && !halted_at; frame++) retro_run();
    if (!halted_at || !!dynarec_enable != !strcmp(engine, "enabled")) exit(3);
    printf("%08x %u %d %u %u\n", address, operation, wait, state != NULL, halted_at);
}

int main(int argc, char **argv)
{
    if (argc != 3) return 2;
    engine = argv[2][0] == '1' ? "enabled" : "disabled";
    static uint8_t cart[32768];
    FILE *file = fopen(argv[1], "rb");
    if (!file) return 2;
    size_t size = fread(cart, 1, sizeof(cart), file);
    if (!size || fclose(file)) return 2;

    retro_set_environment(environment);
    retro_set_video_refresh(video);
    retro_set_audio_sample_batch(audio);
    retro_set_input_poll(poll);
    retro_set_input_state(input);
    retro_init();
    struct retro_game_info game = {.path = argv[1], .data = cart, .size = sizeof(cart)};
    if (!retro_load_game(&game)) return 2;

    size_t state_size = retro_serialize_size();
    void *state = malloc(state_size);
    if (!state) return 2;
    for (unsigned op = 0; op < 3; op++) {
        measure(0x03001234, op, -1, NULL, 0);
        for (int wait = 0; wait < 4; wait++) {
            measure(0x0e001234, op, wait, NULL, 0);
            measure(0x0fff1234, op, wait, NULL, 0);
            measure(0x10001234, op, wait, NULL, 0);
        }
        measure(0x0e001234, op, -1, NULL, 0);
        measure(0x0e001234, op, 3, state, state_size);
    }
    free(state);
    retro_unload_game();
    retro_deinit();
    return 0;
}
