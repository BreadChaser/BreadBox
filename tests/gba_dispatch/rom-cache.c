/* Use the real ROM loader across sessions with different heap budgets. */
#include <assert.h>
#include <libretro.h>
#include <stdio.h>
#include <string.h>

extern void gba_rom_budget(unsigned blocks);
extern unsigned gamepak_buffer_count;
extern bool gamepak_mini_materialized;
extern bool gamepak_must_swap(void);
extern unsigned char *memory_map_read[];

bool bb_gba_jit(void **rom, void **ram, size_t rom_bytes, size_t ram_bytes)
{
    (void)rom;
    (void)ram;
    (void)rom_bytes;
    (void)ram_bytes;
    return false;
}

static bool environment(unsigned cmd, void *data)
{
    if (cmd == RETRO_ENVIRONMENT_SET_PIXEL_FORMAT)
        return *(enum retro_pixel_format *)data == RETRO_PIXEL_FORMAT_RGB565;
    if (cmd == RETRO_ENVIRONMENT_GET_VARIABLE) {
        struct retro_variable *var = data;
        if (!strcmp(var->key, "gpsp_drc"))
            var->value = "disabled";
        else if (!strcmp(var->key, "gpsp_bios"))
            var->value = "builtin";
        else
            return false;
        return true;
    }
    return false;
}

static void check_load(const char *path, unsigned budget, unsigned blocks, bool mirror, bool swap)
{
    const struct retro_game_info game = {.path = path};
    gba_rom_budget(budget);
    retro_init();
    assert(retro_load_game(&game));
    if (gamepak_buffer_count != blocks)
        fprintf(stderr, "%s: budget %u, allocated %u ROM blocks, expected %u\n",
                path, budget, gamepak_buffer_count, blocks);
    assert(gamepak_buffer_count == blocks);
    assert(gamepak_mini_materialized == mirror && gamepak_must_swap() == swap);
    if (mirror) {
        enum { ROM_PAGE = 0x08000000 >> 15, PAGES_PER_MIB = 32 };
        const unsigned char *first = memory_map_read[ROM_PAGE];
        for (unsigned copy = 1; copy < 4; ++copy) {
            const unsigned char *alias = memory_map_read[ROM_PAGE + copy * PAGES_PER_MIB];
            assert(first && alias && memcmp(first, alias, 192) == 0);
        }
    }
    retro_unload_game();
    retro_deinit();
    assert(gamepak_buffer_count == 0 && !gamepak_mini_materialized);
}

int main(int argc, char **argv)
{
    assert(argc == 4);
    retro_set_environment(environment);
    check_load(argv[1], 8, 8, false, false);
    check_load(argv[1], 9, 8, false, false);
    check_load(argv[2], 9, 1, true, false);
    check_load(argv[2], 9, 1, true, false);
    check_load(argv[3], 9, 5, false, false);
    check_load(argv[3], 4, 4, false, true);
    puts("ROM cache reload: 8 MiB, 1 MiB mirror, partial block and heap cap PASS");
}
