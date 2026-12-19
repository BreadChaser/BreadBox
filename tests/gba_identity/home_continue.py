#!/usr/bin/env python3
"""Home's GBA Continue card right after an update from 0.9.4.

Runs the production probe (sys_gba.c continue_preview) against a 0.9.4 SD
layout: an old-format Continue point under the old file names and no verified
cartridge identity yet. The card must show without a launch, for the name,
sampled and full-CRC families; another game's Continue must not; a cartridge
with the same header shows it too (the launch asks whose it is)."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / 'tests/look_equivalence'))
from extract import function

probe = function((root / 'systems/gba/sys_gba.c').read_text(), 'continue_preview')
harness = r'''
#define _GNU_SOURCE
#include "sd_mkdir.h"
#include "bb_system.h"
#include "gba_cart.h"
#include "gba_saveid.h"
#include "bb_state_disk.h"
#include "app_policy.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <zlib.h>
#include <time.h>
typedef uint32_t u32;
const bb_system_t bb_system_gba = {.id = "gba"};
static bool adopted;   /* the first launch adopted and re-tagged the Continue point */
bool bb_save_continue_peek(const bb_system_t *s, const bb_content_id *id, const unsigned char *owner,
    uint32_t bytes, uint32_t *saved, bool (*cancel)(void *), void *arg)
{ (void)s;(void)id;(void)owner;(void)bytes;(void)cancel;(void)arg; if (adopted && saved) *saved = 7; return adopted; }
int gba_legacy_choose(const char *g, const char *o, bool d) { (void)g;(void)o;(void)d; return 1; }
''' + probe + r'''
static unsigned char rom[1 << 20];
static void write_file(const char *path, const void *data, size_t n)
{ FILE *f = fopen(path, "wb"); assert(f && fwrite(data, 1, n, f) == n && !fclose(f)); }
static void old_continue(const char *name, uint32_t identity, uint32_t size, uint32_t when)
{
    struct { bb_state_header h; unsigned char data[4]; } s = {.h = {.version = 1, .bytes = 4, .identity = identity,
        .content_bytes = size}, .data = {1, 2, 3, 4}};
    memcpy(s.h.magic, "BBGBAST1", 8);
    s.h.crc = crc32(0, s.data, sizeof(s.data));
    char path[512], time[520];
    snprintf(path, sizeof(path), APP_SD_ROOT "/states/gba/%s.state10", name);
    write_file(path, &s, sizeof(s));
    uint32_t stamp[2] = {s.h.crc, when};
    snprintf(time, sizeof(time), "%s.time", path);
    write_file(time, stamp, sizeof(stamp));
}
static double now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000.0 + t.tv_nsec / 1e6;
}
/* Files only change through a launch in the app, which starts a new epoch. */
#define CHANGED() gba_legacy_continue_forget()
static void clear(const char *name)
{
    char path[512], time[520];
    snprintf(path, sizeof(path), APP_SD_ROOT "/states/gba/%s.state10", name);
    snprintf(time, sizeof(time), "%s.time", path);
    assert(!remove(path) && !remove(time));
}
static bool cancel_now(void *arg) { (void)arg; return true; }
int main(void)
{
    assert(!__real_mkdir("sdmc:", 0700));
    const char *dirs[] = {"sdmc:/3ds", APP_SD_ROOT, APP_SD_ROOT "/saves", APP_SD_ROOT "/saves/gba",
        APP_SD_ROOT "/states", APP_SD_ROOT "/states/gba", APP_SD_ROOT "/config", "roms"};
    for (unsigned i = 0; i < sizeof(dirs) / sizeof(*dirs); i++) assert(!mkdir(dirs[i], 0700));
    FILE *h = fopen("header", "rb"); assert(h && fread(rom, 1, 192, h) == 192 && !fclose(h));
    memcpy(rom + 0xac, "BBPS", 4);
    unsigned sum = 0; for (unsigned i = 0xa0; i <= 0xbc; i++) sum += rom[i]; rom[0xbd] = -sum - 0x19;
    write_file("roms/Legacy.gba", rom, sizeof(rom));
    gba_cart_id cart;
    assert(gba_cart_identify("roms/Legacy.gba", &cart));
    uint32_t identity = crc32(0, rom, 192), saved = 0;
    char sampled[GBA_ID_LEN], full[GBA_ID_LEN];
    gba_saveid_header(rom, cart.sample, sampled); memcpy(sampled, "gbs", 3);
    gba_saveid_header(rom, cart.crc, full);
    /* No 0.9.4 Continue: no card. */
    assert(!continue_preview("roms/Legacy.gba", &saved, NULL, NULL));
    /* Each 0.9.4 family shows the card and its date, with no launch and no identity. */
    const char *families[] = {sampled, full, "Legacy"};
    for (unsigned i = 0; i < 3; i++) {
        old_continue(families[i], identity, sizeof(rom), 1000 + i);
        CHANGED();
        saved = 0;
        assert(continue_preview("roms/Legacy.gba", &saved, NULL, NULL) && saved == 1000 + i);
        assert(!gba_cart_cached("roms/Legacy.gba", &cart));   /* displaying wrote nothing */
        clear(families[i]);
        CHANGED();
    }
    /* Another game's or another size's Continue is not this card. */
    old_continue(sampled, identity ^ 1, sizeof(rom), 5);
    CHANGED();
    assert(!continue_preview("roms/Legacy.gba", &saved, NULL, NULL));
    clear(sampled);
    old_continue(sampled, identity, sizeof(rom) / 2, 5);
    CHANGED();
    assert(!continue_preview("roms/Legacy.gba", &saved, NULL, NULL));
    clear(sampled);
    CHANGED();
    /* Same header elsewhere: both show it; the launch asks whose it is. */
    old_continue(sampled, identity, sizeof(rom), 9);
    rom[4096] = 1; write_file("roms/Twin.gba", rom, sizeof(rom));
    CHANGED();
    assert(continue_preview("roms/Legacy.gba", &saved, NULL, NULL) && continue_preview("roms/Twin.gba", &saved, NULL, NULL));
    /* Home pays the search once per session: a cached answer, measured with a
     * states folder of 600 other files. */
    char filler[512];
    for (unsigned i = 0; i < 600; i++) {
        snprintf(filler, sizeof(filler), APP_SD_ROOT "/states/gba/Other %03u.state%u", i / 15, i % 15);
        write_file(filler, "x", 1);
    }
    CHANGED();
    double t0 = now_ms();
    assert(continue_preview("roms/Twin.gba", &saved, NULL, NULL));
    double t1 = now_ms();
    for (unsigned i = 0; i < 100; i++) assert(continue_preview("roms/Twin.gba", &saved, NULL, NULL) && saved == 9);
    double t2 = now_ms();
    printf("Home probe before the first launch (600-file states folder): first %.3f ms, then %.4f ms per visit\n",
           t1 - t0, (t2 - t1) / 100);
    /* A cancelled search is not cached. */
    CHANGED();
    assert(!continue_preview("roms/Twin.gba", &saved, cancel_now, NULL));
    assert(continue_preview("roms/Twin.gba", &saved, NULL, NULL));
    /* Legacy is launched: it claims the shared old save (whose it is was asked).
     * Twin's Home no longer shows Legacy's Continue. */
    char id[GBA_ID_LEN];
    assert(gba_saveid_open("roms/Legacy.gba", id));
    gba_saveid_close();
    CHANGED();
    assert(!continue_preview("roms/Twin.gba", &saved, NULL, NULL));
    /* After the first launch the verified owner decides, as before. */
    assert(gba_cart_identify_peer("roms/Legacy.gba", &cart));
    adopted = false; assert(!continue_preview("roms/Legacy.gba", &saved, NULL, NULL));
    adopted = true; assert(continue_preview("roms/Legacy.gba", &saved, NULL, NULL) && saved == 7);
    puts("PASS Home shows 0.9.4's GBA Continue before the first launch (name, sampled, full-CRC), not another game's or one another cartridge claimed; once per session");
}
'''
with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp)
    (tmp / 'home.c').write_text(harness)
    s = (root / 'systems/gba/gba_cart.c').read_text()
    logo = bytes(int(x, 16) for x in re.findall(r'0x[0-9a-fA-F]+', re.search(r'nintendo_logo\[156\] = \{(.*?)\};', s, re.S)[1]))
    header = bytearray(192); header[4:160] = logo
    (tmp / 'header').write_bytes(header)
    inc = [f'-I{root}/{d}' for d in ('include/breadbox', 'app/ui', 'platform/3ds', 'systems/gba', 'core/deps/libretro-common/include')]
    # the 0.9.5 layout's build, named so (a folder-profile run builds both: tools/build/host-profile-cc.sh)
    subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined', '-g', '-DBB_NEW_GAME_FOLDERS=0', *inc,
                    str(tmp / 'home.c'), f'-I{root}/tests/common', str(root / 'tests/common/sd_mkdir.c'), '-Wl,--wrap=mkdir',
                    *(str(root / f) for f in ('systems/gba/gba_cart.c', 'systems/gba/gba_saveid.c',
                    'systems/gba/gba_legacy.c', 'systems/gba/gba_save_scan.c', 'app/ui/safefile.c', 'app/services/bb_paths.c')), '-lminizip', '-lz', '-o', str(tmp / 'home')], check=True)
    subprocess.run([str(tmp / 'home')], cwd=tmp, check=True)

# New game folders: a cartridge whose identity cannot be known now shows no Continue (the launch decides where its
# progress is), even with an old Continue point on the card.
folders_harness = r'''
#define _GNU_SOURCE
#include "bb_system.h"
#include "gba_cart.h"
#include "gba_saveid.h"
#include "bb_progress_owner.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <zlib.h>
typedef uint32_t u32;
const bb_system_t bb_system_gba = {.id = "gba"};
static int legacy_peeks, routes;
bool gba_cart_cached(const char *path, gba_cart_id *id) { (void)path; (void)id; return false; }
bool gba_cart_identify_cancel(const char *path, gba_cart_id *id, bool (*cancel)(void *), void *arg)
{ (void)path; (void)id; (void)cancel; (void)arg; return false; }
bool gba_legacy_continue_peek(const char *path, uint32_t *saved, bool (*cancel)(void *), void *arg)
{ (void)path; (void)cancel; (void)arg; legacy_peeks++; if (saved) *saved = 5; return true; }
bbp_route_result gba_saveid_progress_route(const char *path, const struct gba_cart_id *c, char *folder, size_t cap, bool create)
{ (void)path; (void)c; (void)folder; (void)cap; (void)create; routes++; return BBP_ROUTE_LEGACY; }
void gba_saveid_key(const struct gba_cart_id *c, char id[GBA_ID_LEN]) { (void)c; id[0] = 0; }
void gba_saveid_continue_key(const struct gba_cart_id *c, char id[GBA_ID_LEN]) { (void)c; id[0] = 0; }
bool bb_save_continue_peek(const bb_system_t *s, const bb_content_id *id, const unsigned char *owner, uint32_t bytes,
    uint32_t *saved, bool (*cancel)(void *), void *arg)
{ (void)s; (void)id; (void)owner; (void)bytes; (void)saved; (void)cancel; (void)arg; return true; }
bool bb_save_continue_peek_at(const bb_system_t *s, const bb_content_id *id, const char *dir, const unsigned char *owner,
    uint32_t bytes, uint32_t *saved, bool (*cancel)(void *), void *arg)
{ (void)s; (void)id; (void)dir; (void)owner; (void)bytes; (void)saved; (void)cancel; (void)arg; return true; }
''' + probe + r'''
int main(void)
{
    uint32_t saved = 0;
    assert(!continue_preview("roms/Unknown.gba", &saved, NULL, NULL) && legacy_peeks == 0 && routes == 0);
    puts("PASS Home shows no GBA Continue while the cartridge's identity is unknown (new game folders)");
    return 0;
}
'''
with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp)
    (tmp / 'home_folders.c').write_text(folders_harness)
    inc = [f'-I{root}/{d}' for d in ('include/breadbox', 'app/ui', 'platform/3ds', 'systems/gba', 'core/deps/libretro-common/include')]
    subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined', '-g',
                    '-DBB_NEW_GAME_FOLDERS=1', '-DBB_MENU_CODE=', *inc, str(tmp / 'home_folders.c'), '-lz', '-o', str(tmp / 'home_folders')], check=True)
    subprocess.run([str(tmp / 'home_folders')], cwd=tmp, check=True)
