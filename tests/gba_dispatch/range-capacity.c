/* Range retirements near RAM cache capacity must leave the guard room every
 * translated block may use. The RAM cache ends at an inaccessible page: fill
 * the cache, retire IWRAM blocks (each retirement emits a dispatch thunk),
 * then translate a block whose first instruction is a 15-register STM, the
 * largest single emission. An overrun touches the page and fails the test. */
#define _GNU_SOURCE
#include <libretro.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include "gpsp_config.h"

extern void gba_smc_config(unsigned, const unsigned char *, uint32_t);
extern unsigned dynarec_enable;
extern uint8_t *ram_translation_cache, *ram_translation_ptr;
extern uint8_t iwram[], ewram[];
extern uint8_t *block_lookup_address_arm(uint32_t pc);
extern uint8_t *block_lookup_address_thumb(uint32_t pc);
extern void smc_invalidate_range(uint32_t address, uint32_t changed);
extern uint32_t gba_ram_cache_capacity;
extern uint32_t iwram_code_min, iwram_code_max, ewram_code_min, ewram_code_max;


enum { GUARD = 2048, TAG = 8, PAIRS = 65 };

#define check(cond, ...) do { if (!(cond)) { fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); exit(1); } } while (0)

#if BB_GBA_TRIAL_RAM_GROW
static bool permit_growth;

bool bb_gba_jit_can_grow(void)
{
    return permit_growth;
}
#endif

/* Before any RAM translation the code ranges are empty, or every STM and
 * PUSH takes the scan (arm_stub.S stm_span_store). */
static void check_empty_ranges(const char *when)
{
    check(iwram_code_min > iwram_code_max && ewram_code_min > ewram_code_max,
          "%s: code ranges not empty: IWRAM [%x, %x], EWRAM [%x, %x]", when,
          iwram_code_min, iwram_code_max, ewram_code_min, ewram_code_max);
}

static void overrun(int sig, siginfo_t *info, void *context)
{
    (void)sig; (void)context;
    static const char text[] = "a translation wrote past the end of the RAM cache\n";
    (void)info;
    (void)!write(2, text, sizeof(text) - 1);
    _exit(2);
}

bool bb_gba_jit(void **rom, void **ram, size_t rom_bytes, size_t ram_bytes)
{
#if BB_GBA_TRIAL_RAM_GROW
    if (permit_growth)
        ram_bytes = RAM_TRANSLATION_CACHE_LARGE_SIZE;
#endif
    size_t page = (size_t)sysconf(_SC_PAGESIZE);
    char *base = mmap(NULL, rom_bytes + ram_bytes + page, PROT_READ | PROT_WRITE | PROT_EXEC,
                      MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (base == MAP_FAILED || mprotect(base + rom_bytes + ram_bytes, page, PROT_NONE))
        return false;
    *rom = base;
    *ram = base + rom_bytes;
    return true;
}

static bool env(unsigned cmd, void *p)
{
    if (cmd == RETRO_ENVIRONMENT_SET_PIXEL_FORMAT)
        return *(enum retro_pixel_format *)p == RETRO_PIXEL_FORMAT_RGB565;
    if (cmd == RETRO_ENVIRONMENT_GET_VARIABLE) {
        struct retro_variable *v = p;
        v->value = !strcmp(v->key, "gpsp_drc") ? "enabled" : !strcmp(v->key, "gpsp_bios") ? "builtin"
                 : !strcmp(v->key, "gpsp_boot_mode") ? "game" : NULL;
        return v->value != NULL;
    }
    if (cmd == RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY || cmd == RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY) {
        *(const char **)p = "/nonexistent";
        return true;
    }
    return false;
}
static void video(const void *p, unsigned w, unsigned h, size_t pitch) { (void)p; (void)w; (void)h; (void)pitch; }
static size_t audio_batch(const int16_t *p, size_t n) { (void)p; return n; }
static void audio(int16_t l, int16_t r) { (void)l; (void)r; }
static void poll(void) {}
static int16_t input(unsigned a, unsigned b, unsigned c, unsigned d) { (void)a; (void)b; (void)c; (void)d; return 0; }

static uint32_t used(void) { return (uint32_t)(ram_translation_ptr - ram_translation_cache); }

#if BB_GBA_TRIAL_RAM_GROW
static void check_capacity_retry(void)
{
    uint32_t *code = (uint32_t *)(ewram + 0x20000);
    const unsigned words = 384;
    bool retried = false;
    for (unsigned block = 0; block < 32 && !retried; block++) {
        unsigned offset = block * (words + 1);
        for (unsigned i = 0; i < words; i++)
            code[offset + i] = 0xe8a1fffd; /* STMIA r1!, fifteen registers */
        code[offset + words] = 0xe12fff1e; /* BX lr */
        uint32_t before = used();
        check(block_lookup_address_arm(0x02020000 + offset * 4), "capacity retry lost block %u", block);
        retried = used() < before;
    }
    check(retried, "translator did not reach capacity");
    unsigned expected = permit_growth ? RAM_TRANSLATION_CACHE_LARGE_SIZE : RAM_TRANSLATION_CACHE_SMALL_SIZE;
    check(gba_ram_cache_capacity == expected, "cache capacity %u, expected %u", gba_ram_cache_capacity, expected);
    retro_reset();
    check_empty_ranges("reset after capacity retry");
    check(used() == 0, "reset left old translated code active");
    printf("Translation capacity retry with %s growth selects %u bytes\n",
           permit_growth ? "permitted" : "denied", expected);
}
#endif

int main(int argc, char **argv)
{
#if BB_GBA_TRIAL_RAM_GROW
    check(argc == 3, "usage: range-capacity cart.gba allow|deny");
    permit_growth = !strcmp(argv[2], "allow");
#else
    check(argc == 2, "usage: range-capacity cart.gba");
#endif
    struct sigaction sa = { .sa_sigaction = overrun, .sa_flags = SA_SIGINFO };
    sigaction(SIGSEGV, &sa, NULL);
    FILE *f = fopen(argv[1], "rb");
    check(f, "cannot open %s", argv[1]);
    fseek(f, 0, SEEK_END);
    size_t len = (size_t)ftell(f);
    fseek(f, 0, SEEK_SET);
    unsigned char *rom = malloc(len);
    check(rom && fread(rom, 1, len, f) == len, "cannot read the cart");
    fclose(f);
    gba_smc_config(23, rom, 0);
    retro_set_environment(env);
    retro_set_video_refresh(video);
    retro_set_audio_sample_batch(audio_batch);
    retro_set_audio_sample(audio);
    retro_set_input_poll(poll);
    retro_set_input_state(input);
    retro_init();
    struct retro_game_info game = { .path = argv[1], .data = rom, .size = len };
    check(retro_load_game(&game) && dynarec_enable, "the dynarec did not start");
    check_empty_ranges("after loading");
    retro_reset();
    check_empty_ranges("after a reset");

    uint32_t *ew = (uint32_t *)ewram, *iw = (uint32_t *)(iwram + 0x8000);
    const uint32_t stm15 = 0xe8a1fffd, bx_lr = 0xe12fff1e, add_r2 = 0xe2822001;
    /* 65 one-instruction IWRAM blocks, ARM and Thumb at each address (65 tags). */
    for (unsigned i = 0; i < PAIRS; i++)
        iw[i] = 0xef004770; /* Thumb: bx lr. ARM: swi */
    for (unsigned i = 0; i < PAIRS; i++)
        check(block_lookup_address_arm(0x03000000 + i * 4) && block_lookup_address_thumb(0x03000000 + i * 4),
              "IWRAM block %u", i);
    ew[0x30000 / 4] = stm15;
    ew[0x30000 / 4 + 1] = bx_lr;

    /* Fill the cache up to its translation limit with a few large EWRAM blocks. */
    uint32_t pc = 0x02000000, tags = PAIRS;
    while (tags < PAIRS + 16) {
        uint32_t limit = gba_ram_cache_capacity - GUARD - tags * TAG;
        if (used() + 100 >= limit)
            break;
        uint32_t room = limit - used() - 48, word = (pc - 0x02000000) / 4, n;
        uint32_t op = room >= 700 ? stm15 : add_r2;
        n = op == stm15 ? room / 700 : room / 12;
        n = n > 500 ? 500 : n;
        if (!n)
            break;
        for (unsigned j = 0; j < n; j++)
            ew[word + j] = op;
        ew[word + n] = bx_lr;
        check(block_lookup_address_arm(pc), "EWRAM filler at %08x", (unsigned)pc);
        pc += (n + 2) * 4;
        tags++;
    }
    uint32_t tag_bytes = (tags + 1) * TAG; /* the next block takes one more tag */
    uint32_t filled = used();
    check(filled + GUARD + tag_bytes + 200 > gba_ram_cache_capacity, "the cache was not filled (%u)", filled);

    /* Retire every IWRAM block. A thunk that would enter the guard room must
     * reset the cache instead. */
    bool reset = false;
    for (unsigned i = 0; i < PAIRS && !reset; i++) {
        uint32_t before = used();
        smc_invalidate_range(0x03000000 + i * 4, 0x0000ffff);
        reset = used() < before;
        check(reset || used() + GUARD + tag_bytes <= gba_ram_cache_capacity,
              "a thunk entered the guard room: %u of %u used, %u bytes of tags",
              used(), gba_ram_cache_capacity, tag_bytes);
    }
    check(reset, "the retirements never reached the guard room (%u used)", used());
    check(block_lookup_address_arm(0x02030000), "the large block did not translate");
    printf("Range thunks near capacity reset the cache; filled %u of %u bytes\n", filled, gba_ram_cache_capacity);
#if BB_GBA_TRIAL_RAM_GROW
    check(gba_ram_cache_capacity == RAM_TRANSLATION_CACHE_SMALL_SIZE,
          "growth happened on invalidation rather than translation overflow");
    check_capacity_retry();
#endif
    return 0;
}
