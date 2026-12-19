/* Exercise bounded cheat input and game transitions through libretro. GPL-2.0-or-later. */
static void check_cheat_regression(void *core, const char *test)
{
    ENTRY(core, retro_run);
    ENTRY(core, retro_serialize);
    ENTRY(core, retro_unserialize);
    ENTRY(core, retro_serialize_size);
    ENTRY(core, retro_cheat_set);
    ENTRY(core, retro_cheat_reset);
    ENTRY(core, retro_get_memory_size);
    ENTRY(core, retro_get_memory_data);
    size_t length = call_retro_serialize_size();
    unsigned char *base = malloc(length), *expected = malloc(length), *actual = malloc(length);
    if (!length || !base || !expected || !actual || !call_retro_serialize(base, length))
        fail("Could not capture the initial cheat regression state");

    if (!strcmp(test, "bounded")) {
        unsigned char *sram = call_retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
        if (!sram || call_retro_get_memory_size(RETRO_MEMORY_SAVE_RAM) != 2048)
            fail("Expected the cheat test cartridge to have battery RAM");
        memset(sram, 0x5a, 2048);
        unsigned char saved[2048];
        memcpy(saved, sram, sizeof(saved));
        if (!call_retro_serialize(base, length))
            fail("Could not capture unsaved battery progress");
        call_retro_run();
        if (!call_retro_serialize(expected, length) || !call_retro_unserialize(base, length))
            fail("Could not capture the unmodified battery frame");

        /* Make allocation failure deterministic without consuming the host's RAM. */
        const struct rlimit address_space = {128 * 1024 * 1024, 128 * 1024 * 1024};
        if (setrlimit(RLIMIT_AS, &address_space))
            fail("Could not constrain address space for the oversized index");
        char oversized[2048];
        memset(oversized, ' ', sizeof(oversized));
        memcpy(oversized + sizeof(oversized) - sizeof("7E0100:5A"), "7E0100:5A", sizeof("7E0100:5A"));
        call_retro_cheat_set(0, true, oversized);
        for (unsigned i = 32; i < 512; ++i)
            call_retro_cheat_set(i, true, "7E0100:5A");
        call_retro_cheat_set(1u << 24, true, "7E0100:5A");
        size_t before = samples;
        call_retro_run();
        if (core_faults || samples == before || !call_retro_serialize(actual, length) ||
            memcmp(expected, actual, length) || memcmp(saved, sram, sizeof(saved)))
            fail("Hostile cheats changed the session, poisoned the battery or stopped emulation");
    } else if (!strcmp(test, "multi")) {
        call_retro_cheat_set(0, true, "7E0100:5A");
        call_retro_cheat_set(1, true, "7E0101:5B");
        call_retro_run();
        if (!call_retro_serialize(expected, length) || !call_retro_unserialize(base, length))
            fail("Could not capture the two-code reference frame");
        call_retro_cheat_reset();
        call_retro_cheat_set(0, true, " 7E0100:5A +\t7E0101:5B ");
        call_retro_run();
        if (!call_retro_serialize(actual, length) || memcmp(expected, actual, length))
            fail("A multi-code cheat must apply both parts");
        if (!call_retro_unserialize(base, length))
            fail("Could not restore the multi-code baseline");
        call_retro_cheat_set(0, true, "7E0100:5A + bad");
        call_retro_run();
        if (!call_retro_serialize(actual, length) || !call_retro_unserialize(base, length))
            fail("Could not test atomic refusal of a malformed multi-code cheat");
        call_retro_cheat_reset();
        call_retro_run();
        if (!call_retro_serialize(expected, length) || memcmp(expected, actual, length))
            fail("A malformed multi-code cheat partially applied");
    } else {
        fail("Unknown cheat regression case");
    }
    printf("SNES cheat regression passed: %s\n", test);
    free(actual);
    free(expected);
    free(base);
}

/* The second game's battery byte reports WRAM through the same interface used by the save service. */
static void check_cheat_unload(void *core, const struct retro_game_info *game)
{
    ENTRY(core, retro_run);
    ENTRY(core, retro_load_game);
    ENTRY(core, retro_unload_game);
    ENTRY(core, retro_cheat_set);
    ENTRY(core, retro_get_memory_size);
    ENTRY(core, retro_get_memory_data);

    static const unsigned char read_ram[] = {
        0x78, 0x18, 0xfb, 0xe2, 0x20, /* SEI; CLC; XCE; SEP #$20 */
        0xaf, 0x00, 0x01, 0x7e,       /* LDA $7e0100 */
        0x8f, 0x00, 0x00, 0x70,       /* STA $700000 */
        0x80, 0xf6,                   /* BRA back to LDA */
    };
    unsigned char *rom = malloc(game->size);
    if (!rom || game->size != 32768 || call_retro_get_memory_size(RETRO_MEMORY_SAVE_RAM) != 2048)
        fail("Expected a 32 KiB test cartridge with 2 KiB battery RAM");
    memcpy(rom, game->data, game->size);
    memcpy(rom, read_ram, sizeof(read_ram));
    rom[0x7fc0] = 'B';
    struct retro_game_info second = *game;
    second.data = rom;
    second.path = "second.sfc";

    call_retro_unload_game();
    if (!call_retro_load_game(&second))
        fail("Could not start the second game for its reference frame");
    call_retro_run();
    const unsigned char *battery = call_retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
    if (!battery || !*battery)
        fail("The second game did not copy WRAM to battery RAM");
    unsigned char expected = *battery;

    call_retro_unload_game();
    if (!call_retro_load_game(game))
        fail("Could not restart the first game");
    char code[16];
    snprintf(code, sizeof(code), "7E0100:%02X", expected ^ 0xffu);
    call_retro_cheat_set(0, true, code);
    call_retro_run();

    call_retro_unload_game();
    if (!call_retro_load_game(&second))
        fail("Could not restart the second game");
    call_retro_run();
    call_retro_run();
    battery = call_retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
    if (!battery || *battery != expected)
        fail("The first game's Pro Action Replay patch leaked into the second game");
    call_retro_unload_game();
    free(rom);
    puts("SNES cheat regression passed: unload");
}
