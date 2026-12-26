#define _DEFAULT_SOURCE
/* Regression test for size-trusted index walks (BBI9):
 * - warm boot with unchanged files opens ZERO game files and reuses every cached entry;
 * - old-format BBI8 cache is treated as uncached (full walk, no stale publication, rewrites BBI9);
 * - Hold-Y (refresh=true) re-probes every file;
 * - added, deleted, grown, shrank, and folder-renamed retail-named games are handled cleanly. */
#include "bb_index.h"
#include "bb_system.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

extern unsigned bb_index_test_last_probed(void);
extern unsigned bb_index_test_last_reused(void);

FILE *__real_fopen(const char *path, const char *mode);
static unsigned rom_opens, probe_calls;
FILE *__wrap_fopen(const char *path, const char *mode)
{
    if (path && !strncmp(path, "retail/", 7))
        __atomic_add_fetch(&rom_opens, 1, __ATOMIC_ACQ_REL);
    return __real_fopen(path, mode);
}
const bb_system_t *__real_bb_system_probe_path(const char *path, bb_entry *entry);
const bb_system_t *__wrap_bb_system_probe_path(const char *path, bb_entry *entry)
{
    if (path && !strncmp(path, "retail/", 7))
        __atomic_add_fetch(&probe_calls, 1, __ATOMIC_ACQ_REL);
    return __real_bb_system_probe_path(path, entry);
}

static void wait_done(void)
{
    for (int i = 0; bb_index_busy() && i < 10000; i++) {
        bb_index_poll(true);
        usleep(10000);
    }
    assert(!bb_index_busy());
}

static bool has_path(const bb_system_t *sys, const char *want)
{
    int n = bb_index_count(sys);
    char p[512];
    bb_entry e;
    for (int i = 0; i < n; i++) {
        if (bb_index_get(sys, i, p, sizeof(p), &e) && !strcmp(p, want))
            return true;
    }
    return false;
}

int main(int argc, char **argv)
{
    assert(argc >= 2);
    const char *mode = argv[1];
    const bb_system_t *gba = bb_system_by_id("gba");
    const bb_system_t *ps1 = bb_system_by_id("ps1");
    assert(gba && ps1);

    if (!strcmp(mode, "cold")) {
        bb_index_start("retail", false);
        wait_done();
        assert(bb_index_status() == BB_INDEX_COMPLETE && bb_index_complete());
        assert(bb_index_count(gba) == 2 && bb_index_count(ps1) == 2);
        assert(bb_index_test_last_probed() == 4 && bb_index_test_last_reused() == 0);
        assert(__atomic_load_n(&probe_calls, __ATOMIC_ACQUIRE) == 4);
        assert(__atomic_load_n(&rom_opens, __ATOMIC_ACQUIRE) >= 1);
    } else if (!strcmp(mode, "warm")) {
        bb_index_start("retail", false);
        wait_done();
        assert(bb_index_status() == BB_INDEX_COMPLETE && bb_index_complete());
        assert(bb_index_count(gba) == 2 && bb_index_count(ps1) == 2);
        assert(bb_index_test_last_probed() == 0 && bb_index_test_last_reused() == 4);
        assert(__atomic_load_n(&probe_calls, __ATOMIC_ACQUIRE) == 0);
        assert(__atomic_load_n(&rom_opens, __ATOMIC_ACQUIRE) == 0);
    } else if (!strcmp(mode, "old-bbi8")) {
        bb_index_start("retail", false);
        wait_done();
        assert(bb_index_status() == BB_INDEX_COMPLETE && bb_index_complete());
        assert(bb_index_count(gba) == 2 && bb_index_count(ps1) == 2);
        assert(bb_index_test_last_probed() == 4 && bb_index_test_last_reused() == 0);
        assert(__atomic_load_n(&probe_calls, __ATOMIC_ACQUIRE) == 4);
        FILE *f = __real_fopen("trust-index", "rb");
        assert(f);
        char magic[4] = {0};
        assert(fread(magic, 1, 4, f) == 4 && !memcmp(magic, "BBI9", 4));
        fclose(f);
    } else if (!strcmp(mode, "hold-y")) {
        bb_index_start("retail", true);
        wait_done();
        assert(bb_index_status() == BB_INDEX_COMPLETE && bb_index_complete());
        assert(bb_index_count(gba) == 2 && bb_index_count(ps1) == 2);
        assert(bb_index_test_last_probed() == 4 && bb_index_test_last_reused() == 0);
        assert(__atomic_load_n(&probe_calls, __ATOMIC_ACQUIRE) == 4);
        assert(__atomic_load_n(&rom_opens, __ATOMIC_ACQUIRE) >= 1);
    } else if (!strcmp(mode, "grew")) {
        bb_index_start("retail", false);
        wait_done();
        assert(bb_index_status() == BB_INDEX_COMPLETE && bb_index_complete());
        assert(bb_index_count(gba) == 2 && bb_index_count(ps1) == 2);
        assert(bb_index_test_last_probed() == 1 && bb_index_test_last_reused() == 3);
        assert(__atomic_load_n(&probe_calls, __ATOMIC_ACQUIRE) == 1);
        assert(__atomic_load_n(&rom_opens, __ATOMIC_ACQUIRE) == 1);
    } else if (!strcmp(mode, "shrank-invalid")) {
        bb_index_start("retail", false);
        wait_done();
        assert(bb_index_status() == BB_INDEX_COMPLETE && bb_index_complete());
        assert(bb_index_count(gba) == 1 && bb_index_count(ps1) == 2);
        assert(bb_index_test_last_probed() == 0 && bb_index_test_last_reused() == 3);
        assert(__atomic_load_n(&probe_calls, __ATOMIC_ACQUIRE) == 1);
        assert(!has_path(gba, "retail/(2001) Nintendo Game Boy Advance/Metroid Fusion (USA).gba"));
    } else if (!strcmp(mode, "deleted-and-added")) {
        bb_index_start("retail", false);
        wait_done();
        assert(bb_index_status() == BB_INDEX_COMPLETE && bb_index_complete());
        assert(bb_index_count(gba) == 2 && bb_index_count(ps1) == 1);
        assert(bb_index_test_last_probed() == 1 && bb_index_test_last_reused() == 2);
        assert(__atomic_load_n(&probe_calls, __ATOMIC_ACQUIRE) == 1);
        assert(has_path(gba, "retail/(2001) Nintendo Game Boy Advance/Castlevania - Aria of Sorrow (USA).gba"));
        assert(!has_path(ps1, "retail/(1994) Sony PlayStation/Final Fantasy VII (USA) (Disc 1).cue"));
    } else if (!strcmp(mode, "renamed-folder")) {
        bb_index_start("retail", false);
        wait_done();
        assert(bb_index_status() == BB_INDEX_COMPLETE && bb_index_complete());
        assert(bb_index_count(gba) == 2 && bb_index_count(ps1) == 1);
        assert(bb_index_test_last_probed() == 2 && bb_index_test_last_reused() == 1);
        assert(__atomic_load_n(&probe_calls, __ATOMIC_ACQUIRE) == 2);
        assert(has_path(gba, "retail/GBA Favorites/Golden Sun (USA).zip"));
        assert(has_path(gba, "retail/GBA Favorites/Castlevania - Aria of Sorrow (USA).gba"));
        assert(!has_path(gba, "retail/(2001) Nintendo Game Boy Advance/Golden Sun (USA).zip"));
    } else {
        fprintf(stderr, "unknown mode: %s\n", mode);
        return 2;
    }

    bb_index_shutdown();
    return 0;
}
