/* Cold adapter for gba.c's prepare / resolve / core-load sequence. */
#include <3ds.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "bb_system.h"
#include "gba_cart_vfs.h"
#include "gba_saveid.h"
#include "cold_code.h"
#include "ui_trace.h"
#include "libretro.h"
#include "bb_after_game.h"

extern void gpsp_filestream_vfs_init(const struct retro_vfs_interface_info *);
extern void log_printf(const char *, ...);
static const char *prepared, *source_path;
static gba_cart_id expected;
static unsigned char *resident[32];
static unsigned blocks;
static unsigned linear_blocks;
static bool custom_vfs;
static bool (*show_progress)(unsigned, unsigned);

static void release_resident(void)
{
    gba_cart_vfs_finish();
    while (blocks > linear_blocks) free(resident[--blocks]);
    while (blocks) linearFree(resident[--blocks]);
    linear_blocks = 0;
}

void gba_cart_launch_end(void)
{
    release_resident();
    if (custom_vfs) {
        const struct retro_vfs_interface_info default_vfs = {0};
        gpsp_filestream_vfs_init(&default_vfs);
        custom_vfs = false;
    }
    prepared = source_path = NULL;
}

void gba_cart_launch_begin(const char *source, const char *path, const gba_cart_id *archive,
                           bool cache_hit, bool (*progress)(unsigned, unsigned))
{
    gba_cart_launch_end();
    gba_legacy_continue_forget();
    prepared = path;
    source_path = source;
    expected = *archive;
    /* A loose file's sampled hint is only for preparation. A ZIP's
     * extracted bytes must still match the archive identity. */
    if (cache_hit && !strcmp(source, path)) expected.size = 0;
    show_progress = progress;
}

const char *gba_cart_launch_source(void) {return source_path;}

/* Settling old saves after the cartridge check: the same loading card, driven
 * by the count of library cartridges checked. False when the app is closing. */
PSX3D_COLD bool gba_legacy_progress(unsigned done, unsigned total)
{
    return gba_launch_progress_peers(done, total);
}

/* Copying them: the same card, driven by the files of the old family. */
PSX3D_COLD bool gba_legacy_copy_progress(unsigned done, unsigned total)
{
    ui_trace_begin("Preparing GBA game", (int)total, (int)done, 0);   /* development status: the copy is moving */
    return gba_launch_progress_copy(done, total);
}

bool gba_cart_launch_pending(const char *path)
{
    return prepared && !strcmp(prepared, path);
}

static BB_MENU_CODE void use_cart_vfs(void)
{
    struct retro_vfs_interface_info info;
    gba_cart_vfs_interface(&info);
    gpsp_filestream_vfs_init(&info);
    custom_vfs = true;
}

bool gba_cart_launch_identify(const char *path, gba_cart_id *cart)
{
    /* Hash the bytes staged for gpSP before choosing a writable save. */
    u64 start = osGetTime();
    enum { MiB = 1024*1024, HEAP_RESERVE = 3*MiB, LINEAR_RESERVE = MiB };
    unsigned heap = bb_heap_available(), linear = linearSpaceFree();
    /* The unchanged runner uses this budget after allocating its texture.
     * Stage no more than that upper bound. Linear RAM is a separate pool. */
    unsigned want = heap > HEAP_RESERVE ? (heap - HEAP_RESERVE) / MiB : 0;
    unsigned room = linear > LINEAR_RESERVE ? (linear - LINEAR_RESERVE) / MiB : 0;
    struct stat st;
    if (stat(path, &st) || st.st_size < 192) return false;
    unsigned rom_blocks = (gba_cart_mapped_bytes(st.st_size) + MiB - 1) / MiB;
    if (want > rom_blocks) want = rom_blocks;
    while (blocks < want && blocks < room) {
        resident[blocks] = linearAlloc(MiB);
        if (!resident[blocks]) break;
        blocks++;
    }
    linear_blocks = blocks;
    /* If the pools cannot both hold the maximum, heap staging also reduces
     * the runner's subsequent ROM budget. Keep its minimum four heap blocks. */
    while (blocks < want && bb_heap_available() >= HEAP_RESERVE + 5*MiB) {
        resident[blocks] = malloc(MiB);
        if (!resident[blocks]) break;
        blocks++;
    }
    bool ok = gba_cart_vfs_prepare(path, resident, blocks, MiB, cart, release_resident, show_progress);
    if (ok && expected.size && memcmp(expected.digest, cart->digest, GBA_DIGEST_BYTES)) {
        gba_cart_forget_extraction(path);
        ok = false;
    }
    if (!ok) { gba_cart_launch_end(); return false; }
    log_printf("gba: verified %lu cartridge bytes in %llu ms\n",
               (unsigned long)cart->size, (unsigned long long)(osGetTime() - start));
    /* The hint for the next launch's quick check is written after the game, once the shelf is back. */
    gba_cart_remember_later(source_path, strcmp(source_path, path) ? path : NULL, cart);
    bb_after_game_post(gba_cart_hint_flush);
    use_cart_vfs();
    return true;
}
