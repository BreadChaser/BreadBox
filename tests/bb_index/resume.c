/* The game count while the index rescans, is stopped for a game, and starts again (Old 3DS report: "the game amount
 * keeps jumping up and down"; a launch mid-scan threw the scan away).
 *  1. a rescan behind a valid cache never shows fewer games than the cache lists;
 *  2. a first scan stopped part way leaves a whole cache of what it found; the next start shows those games at once,
 *     opens only the files it does not list, and the count only grows;
 *  3. the same for a rescan that has found new games: the cached games it had not reached stay in the file;
 *  4. the count a screen prints (bb_system_total_shown) never falls until the library has settled, then is exact.
 * Run from tests/bb_index/run.sh in a folder with the fixture `resume` (400 GBA games). */
#define _DEFAULT_SOURCE
#include "bb_index.h"
#include "bb_registry.h"
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#define CACHE "resume-index"
extern unsigned bb_index_test_checkpoint_ms, bb_index_test_checkpoints;
extern unsigned bb_index_test_last_reused(void), bb_index_test_last_probed(void);
int bb_platform_count(const bb_system_t *system) { return bb_index_count(system); }
static const bb_system_t *gba;

static void forget_cache(void)
{
    static const char *const suffix[] = {"", ".bak", ".tmp", ".bad", ".bad2"};
    for (unsigned i = 0; i < sizeof(suffix) / sizeof(*suffix); i++) {
        char name[64];
        snprintf(name, sizeof(name), CACHE "%s", suffix[i]);
        remove(name);
    }
}
/* How many games the cache file on disk lists (its header), 0 when there is none. */
static unsigned cache_games(void)
{
    unsigned char h[12];
    FILE *f = fopen(CACHE, "rb");
    if (!f) return 0;
    size_t got = fread(h, 1, sizeof(h), f);
    fclose(f);
    return got == sizeof(h) ? h[8] | h[9] << 8 | h[10] << 16 | (unsigned)h[11] << 24 : 0;
}
static void wait_idle(void)
{
    for (int i = 0; bb_index_busy() && i < 12000; i++) { bb_index_poll(true); usleep(2000); }
    assert(!bb_index_busy());
}
/* Samples the count until the scan ends: never below `least`, never falling from one sample to the next once a game was
 * seen (unless a scan is expected to find fewer games than the list it replaces). Returns the first non-zero sample. */
static unsigned watch(unsigned least, unsigned exact_total_floor, bool raw_only_grows)
{
    unsigned first = 0, last = 0;
    do {
        unsigned n = (unsigned)bb_index_gba_count();
        if (n) { if (!first) first = n; assert(n >= least); }
        assert(n >= last || !raw_only_grows);   /* never back down */
        if (n) last = n;
        assert((unsigned)bb_system_total_shown() >= exact_total_floor || !exact_total_floor);
        usleep(500);
    } while (bb_index_busy());
    return first;
}
static void add_games(unsigned count)
{
    for (unsigned i = 0; i < count; i++) {
        char cmd[160];
        snprintf(cmd, sizeof(cmd), "cp resume/Advance-000.gba resume/Added-%03u.gba", i);
        assert(!system(cmd));
    }
}
static void stop_when(unsigned games)
{
    for (int i = 0; (unsigned)bb_index_gba_count() < games && i < 20000; i++) usleep(500);
    assert((unsigned)bb_index_gba_count() >= games);
    bb_index_stop_request();   /* what a game launch does */
    bb_index_shutdown();
}

int main(void)
{
    gba = bb_system_by_id("gba");
    forget_cache();
    bb_index_test_checkpoint_ms = 1;

    /* 1. a rescan over a valid cache: the count stays on the cache's count (no drop, no climb from zero) */
    bb_index_start("resume", false); wait_idle();
    assert(bb_index_gba_count() == 400 && cache_games() == 400 && bb_index_status() == BB_INDEX_COMPLETE);
    unsigned generation = bb_index_generation();
    bb_index_start("resume", true);
    assert(watch(400, 0, true) == 400 && bb_index_gba_count() == 400 && bb_index_generation() == generation);
    assert(bb_index_status() == BB_INDEX_COMPLETE && cache_games() == 400);

    /* 2. a first scan stopped part way: whole cache, resumed without opening what it lists, count only grows */
    bb_index_shutdown(); forget_cache();
    unsigned before = bb_index_test_checkpoints;
    bb_index_start("resume", false);
    stop_when(100);
    unsigned saved = cache_games();
    assert(bb_index_test_checkpoints > before && saved > 0 && saved < 400);
    bb_index_start("resume", false);
    unsigned first = watch(saved, 0, true);
    assert(first >= saved && bb_index_gba_count() == 400 && bb_index_status() == BB_INDEX_COMPLETE && cache_games() == 400);
    assert(bb_index_test_last_reused() >= saved && bb_index_test_last_probed() <= 400 - saved);

    /* 3. a rescan that found new games, stopped: the cache keeps the cached games and the new ones it had found */
    add_games(60);
    before = bb_index_test_checkpoints;
    bb_index_start("resume", true);
    for (int i = 0; bb_index_test_checkpoints == before && i < 20000; i++) usleep(500);
    assert(bb_index_test_checkpoints > before);
    bb_index_stop_request(); bb_index_shutdown();
    saved = cache_games();
    assert(saved >= 400 && saved <= 460);   /* never fewer than the cache it replaced, never more than exist */
    bb_index_start("resume", false);
    first = watch(saved, 0, true);
    assert(first >= saved && bb_index_gba_count() == 460 && bb_index_status() == BB_INDEX_COMPLETE && cache_games() == 460);

    /* 4. the printed count: held through the stop, the empty restart and the climb; exact once settled */
    assert(bb_system_total_shown() == 460);
    bb_index_shutdown();
    assert(bb_system_total() == 0 && bb_system_total_shown() == 460);   /* the list is put away for a game */
    forget_cache();   /* worst case: no cache at all, the count climbs from nothing */
    bb_index_start("resume", false);
    watch(0, 460, true);
    assert(bb_index_gba_count() == 460 && bb_system_total_shown() == 460);
    for (unsigned i = 0; i < 60; i++) {   /* games removed from the card: exact after the scan, held during it */
        char name[64];
        snprintf(name, sizeof(name), "resume/Added-%03u.gba", i);
        assert(!remove(name));
    }
    bb_index_start("resume", true);
    watch(0, 460, false);
    assert(bb_index_gba_count() == 400 && bb_system_total_shown() == 400);
    bb_index_start("nogba", false);   /* another folder starts again: no old number */
    watch(0, 0, false);
    assert(bb_index_gba_count() == 0 && bb_system_total_shown() == 3 && bb_index_status() == BB_INDEX_COMPLETE);
    bb_index_shutdown();
    forget_cache();
    puts("bb_index: count stays on the cache through a rescan, a stopped scan resumes from its checkpoint, shown count never dips: PASS");
    return 0;
}
