/* Count game.id opens during a folder-layout game card open across NES, GB, GBA and PS1.
 * Run with --measure to print trunk counts without asserting == 1. */
#define _GNU_SOURCE
#include "../common/sd_mkdir.h"
#include "bbfs.h"
#include "bb_gen.h"
#include "bb_move.h"
#include "bb_paths.h"
#include "bb_progress_owner.h"
#include "nes_progress.h"
#include "ps1_move.h"
#include "safefile.h"
#include <assert.h>
#include <ctype.h>
#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

static atomic_uint game_id_opens;
static char game_id_filter[512];
static bool measure_only;

static char sidecar_probe_path[600];
static char sidecar_probe_folder[512];
static char sidecar_probe_gid[600];
static unsigned sidecar_before_opens;
static bool sidecar_saw_open;

static char short_read_path[600];
static FILE *short_read_stream;
static unsigned short_read_calls;

FILE *__real_fopen(const char *path, const char *mode);
size_t __real_fread(void *ptr, size_t size, size_t nmemb, FILE *stream);
int __real_ferror(FILE *stream);

size_t __wrap_fread(void *ptr, size_t size, size_t nmemb, FILE *stream)
{
	if (short_read_stream && stream == short_read_stream) {
		size_t total = size * nmemb;
		size_t half = total > 4 ? 4 : (total > 1 ? total / 2 : 0);
		short_read_calls++;
		return size ? __real_fread(ptr, 1, half, stream) / size : 0;
	}
	return __real_fread(ptr, size, nmemb, stream);
}

int __wrap_ferror(FILE *stream)
{
	if (short_read_stream && stream == short_read_stream) {
		short_read_stream = NULL;
		short_read_path[0] = 0;
		return 1;
	}
	return __real_ferror(stream);
}

static unsigned cache_read_opens(const char *folder, const char *gid, unsigned char *out, size_t *len_out, int *rc_out)
{
	char prev_filter[512];
	memcpy(prev_filter, game_id_filter, sizeof prev_filter);
	snprintf(game_id_filter, sizeof game_id_filter, "%s", folder);
	game_id_opens = 0;
	bool entered = bbg_owner_id_peek_enter();
	assert(entered);
	unsigned char buf[BBG_STRONG_MAX];
	size_t n = 0;
	int rc = bbg_owner_id_read(gid, buf, &n);
	bbg_owner_id_peek_leave(entered);
	unsigned opens = game_id_opens;
	memcpy(game_id_filter, prev_filter, sizeof game_id_filter);
	if (out && rc == BBG_OWNER_ID_OK) memcpy(out, buf, n);
	if (len_out) *len_out = n;
	if (rc_out) *rc_out = rc;
	return opens;
}

FILE *__wrap_fopen(const char *path, const char *mode)
{
	if (path && sidecar_probe_path[0] && mode && strchr(mode, 'w') && !strcmp(path, sidecar_probe_path)) {
		/* Before hook must already have dropped the cache before opening the file for write. */
		sidecar_probe_path[0] = 0;
		sidecar_before_opens = cache_read_opens(sidecar_probe_folder, sidecar_probe_gid, NULL, NULL, NULL);
		sidecar_saw_open = true;
		/* Cache is now re-populated mid-write so the after hook is tested independently once write returns. */
	}
	if (path && (!game_id_filter[0] || strstr(path, game_id_filter))) {
		size_t n = strlen(path);
		if (n >= 8 && !strcmp(path + n - 8, "/game.id")) {
			unsigned n = atomic_fetch_add(&game_id_opens, 1) + 1;
			if (measure_only) fprintf(stderr, "  fopen[%u] %s\n", n, path);
		}
	}
	FILE *f = __real_fopen(path, mode);
	if (f && path && short_read_path[0] && mode && strchr(mode, 'r') && !strcmp(path, short_read_path))
		short_read_stream = f;
	return f;
}

/* Host stubs required by ps1_move.c and bb_slot_launch.c */
bool saveid_unreadable;
bool saveid_provisional;
void log_printf(const char *fmt, ...) { (void)fmt; }
void saveid_begin(const char *path, const char *serial, char *out, size_t cap)
{
	(void)path; (void)serial;
	if (cap) out[0] = 0;
}
void saveid_plan_begin(const char *path, char *name, size_t len, bool (*absent)(const char *))
{
	(void)path; (void)absent;
	if (len) name[0] = 0;
}
void ps1_cfg_card_reset(void) {}
void ps1_cfg_card_set_folder(const char *folder) { (void)folder; }
void ps1_cfg_card_set_name(const char *name) { (void)name; }
bool ps1_cfg_card_read(int slot, char *out, size_t cap) { (void)slot; if (cap) out[0] = 0; return false; }

static void mk_p(const char *path)
{
	char tmp[512];
	assert(snprintf(tmp, sizeof tmp, "%s", path) < (int)sizeof tmp);
	for (char *p = tmp + 1; *p; p++) {
		if (*p == '/') {
			*p = 0;
			(void)mkdir(tmp, 0700);
			*p = '/';
		}
	}
	(void)mkdir(tmp, 0700);
}

static void write_raw(const char *path, const void *data, size_t len)
{
	char dir[512];
	const char *sl = strrchr(path, '/');
	if (sl) {
		assert((size_t)(sl - path) < sizeof dir);
		memcpy(dir, path, (size_t)(sl - path));
		dir[sl - path] = 0;
		mk_p(dir);
	}
	FILE *f = __real_fopen(path, "wb");
	assert(f && fwrite(data, 1, len, f) == len && fclose(f) == 0);
}

static bbp_legacy_result no_legacy(void *ctx) { (void)ctx; return BBP_LEGACY_CLEAR; }
static int noop_job(const bbg_game *owner, const bbp_game *game, void *ctx)
{
	(void)owner; (void)game; (void)ctx;
	return 1;
}

typedef struct { unsigned char digest[32]; uint32_t crc; } gba_rec;
typedef struct { char magic[8]; char key[32]; uint32_t crc; } gb_rec;

typedef struct {
	const char *name;
	char folder[512];
	int (*open_job_a)(void *ctx, char out[512]);
	int (*open_job_b)(void *ctx);
	int (*start_game)(void *ctx, char out[512]);
	void *ctx;
} sys_case;

/* ---- NES ---- */
typedef struct {
	bb_content_id cart, legacy;
	bb_nes_owner owner;
	const char *title;
} nes_ctx;

static nes_ctx *g_nes_active;
static int nes_earlier_cb(const char *path)
{
	(void)path;
	return bb_nes_earlier_saves(&g_nes_active->cart, &g_nes_active->legacy, &g_nes_active->owner, g_nes_active->title);
}
static int nes_job_a(void *ctx, char out[512])
{
	nes_ctx *c = ctx;
	return bb_nes_progress_route(out, &c->cart, &c->legacy, NULL, c->title, &c->owner, false) == BBP_ROUTE_NEW ? 1 : 0;
}
static int nes_job_b(void *ctx)
{
	g_nes_active = ctx;
	return bbp_visit_owner(nes_earlier_cb, "sdmc:/roms/nes/game.nes", noop_job, NULL, true);
}
static int nes_start(void *ctx, char out[512])
{
	nes_ctx *c = ctx;
	return bb_nes_progress_route(out, &c->cart, &c->legacy, NULL, c->title, &c->owner, true) == BBP_ROUTE_NEW ? 1 : 0;
}

static nes_ctx make_nes(unsigned char seed, const char *key, const char *title)
{
	nes_ctx c = {0};
	c.cart.crc = 0xD4450000u | seed;
	snprintf(c.cart.key, sizeof c.cart.key, "%s", key);
	c.legacy.crc = 0x11110000u | seed;
	snprintf(c.legacy.key, sizeof c.legacy.key, "NES-LEG-%02X", seed);
	memcpy(c.owner.magic, BB_NES_OWNER_MAGIC, sizeof c.owner.magic);
	for (unsigned i = 0; i < sizeof c.owner.digest; i++) c.owner.digest[i] = (unsigned char)(seed * 37u + i);
	c.owner.crc = crc32(0, c.owner.digest, sizeof c.owner.digest);
	c.title = title;
	return c;
}

/* ---- GB ---- */
typedef struct {
	gb_rec rec;
	char tag[26];
	const char *full, *sampled, *title;
} gb_ctx;

static void fill_gb_spec(gb_ctx *c, bbp_cartridge_owner *chk, bbp_game *game, bbm_game *move, bbp_folder_owner *spec)
{
	*chk = (bbp_cartridge_owner){&c->rec, sizeof c->rec.magic};
	*game = (bbp_game){.system = "gb", .key = c->full};
	*move = (bbm_game){.old = game, .profile_key = c->sampled};
	*spec = (bbp_folder_owner){
		.system_folder = BBP_SYSTEM_FOLDER_GB, .title = c->title, .tag = c->tag,
		.owner_record = &c->rec, .owner_bytes = sizeof c->rec,
		.verify = bbp_verify_cartridge_owner, .context = chk, .move = move,
	};
}
static gb_ctx *g_gb_active;
static int gb_earlier_cb(const char *path)
{
	(void)path;
	bbp_cartridge_owner chk; bbp_game game; bbm_game move; bbp_folder_owner spec;
	fill_gb_spec(g_gb_active, &chk, &game, &move, &spec);
	return bbp_earlier_saves(&spec);
}
static int gb_job_a(void *ctx, char out[512])
{
	bbp_cartridge_owner chk; bbp_game game; bbm_game move; bbp_folder_owner spec;
	fill_gb_spec(ctx, &chk, &game, &move, &spec);
	return bbp_route_key_family(out, 512, &spec, &game, ((gb_ctx *)ctx)->sampled, false) == BBP_ROUTE_NEW ? 1 : 0;
}
static int gb_job_b(void *ctx)
{
	g_gb_active = ctx;
	return bbp_visit_owner(gb_earlier_cb, "sdmc:/roms/gb/game.gb", noop_job, NULL, true);
}
static int gb_start(void *ctx, char out[512])
{
	bbp_cartridge_owner chk; bbp_game game; bbm_game move; bbp_folder_owner spec;
	fill_gb_spec(ctx, &chk, &game, &move, &spec);
	return bbp_route_key_family(out, 512, &spec, &game, ((gb_ctx *)ctx)->sampled, true) == BBP_ROUTE_NEW ? 1 : 0;
}
static gb_ctx make_gb(const char *full, const char *sampled, const char *tag, const char *title)
{
	gb_ctx c = {0};
	memcpy(c.rec.magic, "BBGBFOL1", 8);
	snprintf(c.rec.key, sizeof c.rec.key, "%s", full);
	c.rec.crc = crc32(0, (const Bytef *)c.rec.key, sizeof c.rec.key);
	snprintf(c.tag, sizeof c.tag, "%s", tag);
	c.full = full; c.sampled = sampled; c.title = title;
	return c;
}

/* ---- GBA ---- */
typedef struct {
	gba_rec rec;
	char key[32], owner_hex[65], tag[16];
	const char *title;
} gba_ctx;

static void fill_gba_spec(gba_ctx *c, bbp_cartridge_owner *chk, bbp_game *game, bbm_game *move, bbp_folder_owner *spec)
{
	*chk = (bbp_cartridge_owner){&c->rec, 0};
	*game = (bbp_game){.system = "gba", .key = c->key, .history_key = c->key};
	*move = (bbm_game){.old = game, .dest_history_key = c->owner_hex, .settings_in_config = true};
	*spec = (bbp_folder_owner){
		.system_folder = BBP_SYSTEM_FOLDER_GBA, .title = c->title, .tag = c->tag,
		.owner_record = &c->rec, .owner_bytes = sizeof c->rec,
		.verify = bbp_verify_cartridge_owner, .context = chk, .move = move,
		.folder_authoritative = true, .keeps_flat = true,
	};
}
static gba_ctx *g_gba_active;
static int gba_earlier_cb(const char *path)
{
	(void)path;
	bbp_cartridge_owner chk; bbp_game game; bbm_game move; bbp_folder_owner spec;
	fill_gba_spec(g_gba_active, &chk, &game, &move, &spec);
	return bbp_earlier_saves(&spec);
}
static int gba_job_a(void *ctx, char out[512])
{
	bbp_cartridge_owner chk; bbp_game game; bbm_game move; bbp_folder_owner spec;
	fill_gba_spec(ctx, &chk, &game, &move, &spec);
	return bbp_route_game_folder(out, 512, &spec, no_legacy, NULL, false) == BBP_ROUTE_NEW ? 1 : 0;
}
static int gba_job_b(void *ctx)
{
	g_gba_active = ctx;
	return bbp_visit_owner(gba_earlier_cb, "sdmc:/roms/gba/game.gba", noop_job, NULL, true);
}
static int gba_start(void *ctx, char out[512])
{
	bbp_cartridge_owner chk; bbp_game game; bbm_game move; bbp_folder_owner spec;
	fill_gba_spec(ctx, &chk, &game, &move, &spec);
	return bbp_route_game_folder(out, 512, &spec, no_legacy, NULL, true) == BBP_ROUTE_NEW ? 1 : 0;
}
static gba_ctx make_gba(unsigned char seed, const char *key, const char *tag, const char *title)
{
	gba_ctx c = {0};
	for (unsigned i = 0; i < sizeof c.rec.digest; i++) c.rec.digest[i] = (unsigned char)(seed * 41u + i);
	c.rec.crc = crc32(0, c.rec.digest, sizeof c.rec.digest);
	snprintf(c.key, sizeof c.key, "%s", key);
	bbp_owner_hex(c.rec.digest, c.owner_hex);
	snprintf(c.tag, sizeof c.tag, "%s", tag);
	c.title = title;
	return c;
}

/* ---- PS1 ---- */
typedef struct {
	const char *save_name;
} ps1_ctx;

static ps1_ctx *g_ps1_active;
static int ps1_earlier_cb(const char *path)
{
	(void)path;
	return ps1_card_owner(g_ps1_active->save_name);
}
static int ps1_job_a(void *ctx, char out[512])
{
	ps1_ctx *c = ctx;
	return ps1_route_for_save("sdmc:/roms/ps1/game.chd", c->save_name, out, 512) == BBP_ROUTE_NEW ? 1 : 0;
}
static int ps1_job_b(void *ctx)
{
	g_ps1_active = ctx;
	return bbp_visit_owner(ps1_earlier_cb, "sdmc:/roms/ps1/game.chd", noop_job, NULL, true);
}
static int ps1_start(void *ctx, char out[512])
{
	ps1_ctx *c = ctx;
	ps1_launch_folder lf;
	if (ps1_launch_folder_for_save("sdmc:/roms/ps1/game.chd", c->save_name, &lf) != BBP_ROUTE_NEW) return 0;
	snprintf(out, 512, "%s", lf.folder);
	return 1;
}

static unsigned measure_card_open(const sys_case *sc, unsigned *ja_out, unsigned *jb_out)
{
	char out[512] = {0};
	snprintf(game_id_filter, sizeof game_id_filter, "%s", sc->folder);
	game_id_opens = 0;
	assert(sc->open_job_a(sc->ctx, out) == 1);
	assert(!strcmp(out, sc->folder));
	unsigned ja = game_id_opens;
	game_id_opens = 0;
	assert(sc->open_job_b(sc->ctx) == 1);
	unsigned jb = game_id_opens;
	game_id_filter[0] = 0;
	if (ja_out) *ja_out = ja;
	if (jb_out) *jb_out = jb;
	return ja + jb;
}

static unsigned check_reopen_reads(const sys_case *sc, unsigned want_opens)
{
	unsigned ja = 0, jb = 0;
	unsigned total = measure_card_open(sc, &ja, &jb);
	assert(total == want_opens);
	return total;
}

static char create_drop_folder[512];
static char create_drop_gid[600];
static unsigned create_drop_opens;
static bool create_drop_saw;
static bbp_legacy_result check_create_drop_legacy(void *ctx)
{
	(void)ctx;
	create_drop_saw = true;
	create_drop_opens = cache_read_opens(create_drop_folder, create_drop_gid, NULL, NULL, NULL);
	return BBP_LEGACY_CLEAR;
}

static void read_file_exact(const char *path, unsigned char *buf, size_t *len_out)
{
	FILE *f = __real_fopen(path, "rb");
	assert(f);
	size_t n = fread(buf, 1, BBG_STRONG_MAX + 1, f);
	assert(fclose(f) == 0 && n > 0 && n <= BBG_STRONG_MAX);
	*len_out = n;
}

static void ensure_warm(const sys_case *sc)
{
	char gid[600];
	assert(snprintf(gid, sizeof gid, "%s/game.id", sc->folder) < (int)sizeof gid);
	bbg_owner_id_drop();
	assert(measure_card_open(sc, NULL, NULL) == 1);
	assert(cache_read_opens(sc->folder, gid, NULL, NULL, NULL) == 0);
}

static void check_invalidations(const sys_case *sc, const sys_case *other)
{
	char gid[600], out[512], tmp[600];
	unsigned ja = 0, jb = 0;

	/* 1. Switch to another game and back -> cache must drop and re-read game.id once. */
	assert(measure_card_open(sc, NULL, NULL) == 1);
	assert(measure_card_open(other, NULL, NULL) == 1);
	assert(measure_card_open(sc, &ja, &jb) == 1 && ja == 1 && jb == 0);

	/* 2. Start and quit the game -> cache must drop and re-read game.id once on reopen. */
	assert(sc->start_game(sc->ctx, out) == 1);
	bbp_session_end();
	assert(measure_card_open(sc, &ja, &jb) == 1 && ja == 1 && jb == 0);

	/* 3. Write to the folder (via safe_write_sidecar) -> before AND after hooks each drop cache. */
	assert(snprintf(gid, sizeof gid, "%s/game.id", sc->folder) < (int)sizeof gid);
	assert(snprintf(tmp, sizeof tmp, "%s/note.bin", sc->folder) < (int)sizeof tmp);
	ensure_warm(sc);
	snprintf(sidecar_probe_folder, sizeof sidecar_probe_folder, "%s", sc->folder);
	snprintf(sidecar_probe_gid, sizeof sidecar_probe_gid, "%s", gid);
	snprintf(sidecar_probe_path, sizeof sidecar_probe_path, "%s", tmp);
	sidecar_saw_open = false;
	sidecar_before_opens = 0;
	assert(safe_write_sidecar(tmp, "hello", 5));
	assert(sidecar_saw_open && sidecar_before_opens == 1);
	/* Re-warmed mid-write; after hook must have dropped it again. */
	assert(cache_read_opens(sc->folder, gid, NULL, NULL, NULL) == 1);

	/* 4. Folder move / generation fence (bbg_fence) -> cache must drop and re-read once. */
	assert(bbg_fence());
	assert(measure_card_open(sc, &ja, &jb) == 1 && ja == 1 && jb == 0);

	/* 5. Mutate game.id on card + bbg_fence: must detect foreign id, never stale match. */
	unsigned char orig[BBG_STRONG_MAX + 1];
	size_t orig_len = 0;
	read_file_exact(gid, orig, &orig_len);

	unsigned char bad[BBG_STRONG_MAX];
	memcpy(bad, orig, orig_len);
	bad[orig_len - 1] ^= 0xFF;
	write_raw(gid, bad, orig_len);
	assert(bbg_fence());
	assert(sc->open_job_a(sc->ctx, out) == 0);

	/* Restore original game.id and fence: card open succeeds again. */
	write_raw(gid, orig, orig_len);
	assert(bbg_fence());
	assert(measure_card_open(sc, &ja, &jb) == 1 && ja == 1 && jb == 0);
}

static void check_all_hooks_individually(const sys_case *sc, const sys_case *other)
{
	char gid[600], other_gid[600], probe[600], sub[600], aside[600], build[600], build_gid[600], out[512];
	unsigned char orig[BBG_STRONG_MAX + 1], other_bytes[BBG_STRONG_MAX + 1];
	size_t orig_len = 0, other_len = 0;
	assert(snprintf(gid, sizeof gid, "%s/game.id", sc->folder) < (int)sizeof gid);
	assert(snprintf(other_gid, sizeof other_gid, "%s/game.id", other->folder) < (int)sizeof other_gid);
	read_file_exact(gid, orig, &orig_len);
	read_file_exact(other_gid, other_bytes, &other_len);

	/* Warm sanity check: second immediate peek is a cache hit (0 opens). */
	assert(measure_card_open(sc, NULL, NULL) == 1);
	assert(cache_read_opens(sc->folder, gid, NULL, NULL, NULL) == 0);

	/* bbfs_create hook (remove with raw unlink so bbfs_unlink cannot mask it). */
	bbfs_file *bf = NULL;
	assert(snprintf(probe, sizeof probe, "%s/probe.tmp", sc->folder) < (int)sizeof probe);
	assert(bbfs_create(probe, &bf) == BBFS_OK && bbfs_close(bf) == BBFS_OK);
	assert(unlink(probe) == 0);
	assert(cache_read_opens(sc->folder, gid, NULL, NULL, NULL) == 1);

	/* bbfs_unlink hook (create with raw write so bbfs_create cannot mask it). */
	write_raw(probe, "x", 1);
	assert(bbfs_unlink(probe) == BBFS_OK);
	assert(cache_read_opens(sc->folder, gid, NULL, NULL, NULL) == 1);

	/* bbfs_rmdir hook (create with raw mkdir so bbfs_create cannot mask it). */
	assert(snprintf(sub, sizeof sub, "%s/empty_sub", sc->folder) < (int)sizeof sub);
	assert(mkdir(sub, 0700) == 0);
	assert(bbfs_rmdir(sub) == BBFS_OK);
	assert(cache_read_opens(sc->folder, gid, NULL, NULL, NULL) == 1);

	/* bbfs_rename FROM hook: swap live folder out with bbfs_rename, put other game's id at live path with raw rename. */
	assert(snprintf(aside, sizeof aside, "%s.aside", sc->folder) < (int)sizeof aside);
	assert(snprintf(build, sizeof build, "%s.build", sc->folder) < (int)sizeof build);
	assert(snprintf(build_gid, sizeof build_gid, "%s/game.id", build) < (int)sizeof build_gid);
	unsigned char got[BBG_STRONG_MAX];
	size_t got_len = 0;
	write_raw(build_gid, other_bytes, other_len);
	ensure_warm(sc);
	assert(bbfs_rename(sc->folder, aside) == BBFS_OK);
	assert(rename(build, sc->folder) == 0);
	assert(cache_read_opens(sc->folder, gid, got, &got_len, NULL) == 1);
	assert(got_len == other_len && !memcmp(got, other_bytes, other_len));
	assert(sc->open_job_a(sc->ctx, out) == 0);
	assert(rename(sc->folder, build) == 0);
	assert(rename(aside, sc->folder) == 0);
	assert(unlink(build_gid) == 0 && rmdir(build) == 0);
	ensure_warm(sc);

	/* bbfs_rename TO hook: move live folder out with raw rename, move other game's folder in with bbfs_rename. */
	write_raw(build_gid, other_bytes, other_len);
	assert(rename(sc->folder, aside) == 0);
	assert(bbfs_rename(build, sc->folder) == BBFS_OK);
	assert(cache_read_opens(sc->folder, gid, got, &got_len, NULL) == 1);
	assert(got_len == other_len && !memcmp(got, other_bytes, other_len));
	assert(sc->open_job_a(sc->ctx, out) == 0);
	assert(rename(sc->folder, build) == 0);
	assert(rename(aside, sc->folder) == 0);
	assert(unlink(build_gid) == 0 && rmdir(build) == 0);
	ensure_warm(sc);

	/* safe_write_direct BEFORE and AFTER hooks (probe on direct.bin.tmp open). */
	assert(snprintf(probe, sizeof probe, "%s/direct.bin", sc->folder) < (int)sizeof probe);
	unsigned char payload[16] = {1, 2, 3, 4};
	safe_format_t fmt = {.size = sizeof payload};
	snprintf(sidecar_probe_folder, sizeof sidecar_probe_folder, "%s", sc->folder);
	snprintf(sidecar_probe_gid, sizeof sidecar_probe_gid, "%s", gid);
	assert(snprintf(sidecar_probe_path, sizeof sidecar_probe_path, "%s.tmp", probe) < (int)sizeof sidecar_probe_path);
	sidecar_saw_open = false;
	sidecar_before_opens = 0;
	assert(safe_write(probe, &fmt, payload, false));
	assert(sidecar_saw_open && sidecar_before_opens == 1);
	/* Re-warmed mid-write; after hook must have dropped it again. */
	assert(cache_read_opens(sc->folder, gid, NULL, NULL, NULL) == 1);

	/* safe_park hook. */
	assert(snprintf(probe, sizeof probe, "%s/park.bin", sc->folder) < (int)sizeof probe);
	write_raw(probe, "park", 4);
	ensure_warm(sc);
	assert(safe_park(probe));
	assert(cache_read_opens(sc->folder, gid, NULL, NULL, NULL) == 1);

	/* safe_remove hook. */
	assert(snprintf(probe, sizeof probe, "%s/rem.bin", sc->folder) < (int)sizeof probe);
	write_raw(probe, "rem", 3);
	ensure_warm(sc);
	safe_remove(probe);
	assert(cache_read_opens(sc->folder, gid, NULL, NULL, NULL) == 1);

	/* bbp_session_end hook alone. */
	ensure_warm(sc);
	bbp_session_end();
	assert(cache_read_opens(sc->folder, gid, NULL, NULL, NULL) == 1);

	/* bbp_session_saves_done hook alone. */
	ensure_warm(sc);
	bbp_session_saves_done();
	assert(cache_read_opens(sc->folder, gid, NULL, NULL, NULL) == 1);

	/* bbp_publish_game_folder hook (early return after drop, no fence). */
	ensure_warm(sc);
	bbp_folder_owner empty_spec = {.system_folder = BBP_SYSTEM_FOLDER_NES, .title = "X", .tag = "NES-X"};
	assert(!bbp_publish_game_folder(out, sizeof out, &empty_spec));
	assert(cache_read_opens(sc->folder, gid, NULL, NULL, NULL) == 1);

	/* bbp_route_game_folder(create=true) hook (checked inside check_legacy before session end). */
	ensure_warm(sc);
	nes_ctx *nc = sc->ctx;
	bbp_cartridge_owner chk = {&nc->owner, sizeof nc->owner.magic};
	bbp_game game = {.system = "nes", .key = nc->cart.key};
	bbm_game mv = {.old = &game};
	bbp_folder_owner spec = {
		.system_folder = BBP_SYSTEM_FOLDER_NES, .title = nc->title, .tag = nc->cart.key,
		.owner_record = &nc->owner, .owner_bytes = sizeof nc->owner,
		.verify = bbp_verify_cartridge_owner, .context = &chk, .move = &mv,
	};
	snprintf(create_drop_folder, sizeof create_drop_folder, "%s", sc->folder);
	snprintf(create_drop_gid, sizeof create_drop_gid, "%s", gid);
	create_drop_saw = false;
	create_drop_opens = 0;
	assert(bbp_route_game_folder(out, sizeof out, &spec, check_create_drop_legacy, NULL, true) == BBP_ROUTE_NEW);
	assert(create_drop_saw && create_drop_opens == 1);
	bbp_session_end();

	/* bbp_earlier_saves non-read-only hook (read_only=false, peek_only=false, no write/fence). */
	ensure_warm(sc);
	g_nes_active = nc;
	assert(bbp_visit_owner(nes_earlier_cb, "sdmc:/roms/nes/game.nes", noop_job, NULL, false) == 1);
	assert(cache_read_opens(sc->folder, gid, NULL, NULL, NULL) == 1);

	/* Failed / short / absent reads must NOT be cached (neither as negative nor as OK). */
	int rc = 0;
	bbg_owner_id_drop();
	write_raw(gid, orig, 10);   /* short/truncated record: rejected by cartridge verifier */
	assert(sc->open_job_a(sc->ctx, out) == 0);
	bbg_owner_id_drop();
	write_raw(gid, orig, 0);    /* empty -> BBG_OWNER_ID_BAD (never cached) */
	assert(cache_read_opens(sc->folder, gid, NULL, NULL, &rc) == 1 && rc == BBG_OWNER_ID_BAD);
	assert(cache_read_opens(sc->folder, gid, NULL, NULL, &rc) == 1 && rc == BBG_OWNER_ID_BAD);
	assert(unlink(gid) == 0);   /* absent -> BBG_OWNER_ID_ABSENT (never cached) */
	assert(cache_read_opens(sc->folder, gid, NULL, NULL, &rc) == 1 && rc == BBG_OWNER_ID_ABSENT);
	assert(cache_read_opens(sc->folder, gid, NULL, NULL, &rc) == 1 && rc == BBG_OWNER_ID_ABSENT);
	/* Unreadable file (skip if running as root where mode 000 is still readable). */
	if (geteuid() != 0) {
		write_raw(gid, orig, orig_len);
		assert(chmod(gid, 0) == 0);
		assert(cache_read_opens(sc->folder, gid, NULL, NULL, &rc) == 1 && rc == BBG_OWNER_ID_ERR);
		assert(cache_read_opens(sc->folder, gid, NULL, NULL, &rc) == 1 && rc == BBG_OWNER_ID_ERR);
		assert(chmod(gid, 0600) == 0);
	}
	/* Read that opens cleanly, returns partial bytes, and fails halfway with ferror() must NOT be cached. */
	write_raw(gid, orig, orig_len);
	bbg_owner_id_drop();
	short_read_stream = NULL;
	short_read_calls = 0;
	assert(snprintf(short_read_path, sizeof short_read_path, "%s", gid) < (int)sizeof short_read_path);
	assert(cache_read_opens(sc->folder, gid, NULL, NULL, &rc) == 1 && rc == BBG_OWNER_ID_ERR);
	assert(short_read_calls >= 1 && !short_read_stream && !short_read_path[0]);
	unsigned char got_after_short[BBG_STRONG_MAX];
	size_t got_after_len = 0;
	assert(cache_read_opens(sc->folder, gid, got_after_short, &got_after_len, &rc) == 1);
	assert(rc == BBG_OWNER_ID_OK && got_after_len == orig_len && !memcmp(got_after_short, orig, orig_len));

	/* Path-length boundary: BBG_PATH - 1 is cached; BBG_PATH sharing the exact prefix is NOT cached
	 * and must never match or overwrite the cached BBG_PATH - 1 folder. */
	char dir_part[201], name_part[200], f_lim[400], f_over[400], g_lim[420], g_over[420];
	memset(dir_part, 'd', 200);
	dir_part[200] = 0;
	size_t prefix_len = strlen(dir_part) + 1;   /* "dddd.../": 201 bytes */
	assert(BBG_PATH > (int)prefix_len + 2);
	size_t n_lim = (size_t)(BBG_PATH - 1) - prefix_len;
	assert(n_lim < sizeof name_part - 2);
	memset(name_part, 'a', n_lim);
	name_part[n_lim] = 0;
	assert(snprintf(f_lim, sizeof f_lim, "%s/%s", dir_part, name_part) == BBG_PATH - 1);
	assert(snprintf(f_over, sizeof f_over, "%s/%sx", dir_part, name_part) == BBG_PATH);
	assert(snprintf(g_lim, sizeof g_lim, "%s/game.id", f_lim) < (int)sizeof g_lim);
	assert(snprintf(g_over, sizeof g_over, "%s/game.id", f_over) < (int)sizeof g_over);
	write_raw(g_lim, orig, orig_len);
	write_raw(g_over, other_bytes, other_len);
	unsigned char pbuf[BBG_STRONG_MAX];
	size_t plen = 0;
	bbg_owner_id_drop();
	assert(cache_read_opens(f_lim, g_lim, pbuf, &plen, &rc) == 1 && rc == BBG_OWNER_ID_OK);
	assert(plen == orig_len && !memcmp(pbuf, orig, orig_len));
	assert(cache_read_opens(f_lim, g_lim, pbuf, &plen, &rc) == 0 && rc == BBG_OWNER_ID_OK);   /* at limit: cached */
	assert(cache_read_opens(f_over, g_over, pbuf, &plen, &rc) == 1 && rc == BBG_OWNER_ID_OK);
	assert(plen == other_len && !memcmp(pbuf, other_bytes, other_len));
	assert(cache_read_opens(f_over, g_over, pbuf, &plen, &rc) == 1 && rc == BBG_OWNER_ID_OK); /* over limit: uncached */
	assert(plen == other_len && !memcmp(pbuf, other_bytes, other_len));
	assert(cache_read_opens(f_lim, g_lim, pbuf, &plen, &rc) == 0 && rc == BBG_OWNER_ID_OK);   /* still intact */
	assert(plen == orig_len && !memcmp(pbuf, orig, orig_len));

	/* Restore original game.id (via bbg_fence so any cache entry is cleanly invalidated). */
	write_raw(gid, orig, orig_len);
	assert(bbg_fence());
	check_reopen_reads(sc, 1);

	/* Case-variant invalidation: always test ASCII case-folding in owner_id_path_affects, and also
	 * exercise bbfs_create on an upper-cased path when the filesystem folds case (run_casefold.sh). */
	char upper[600];
	assert(snprintf(upper, sizeof upper, "%s", sc->folder) < (int)sizeof upper);
	for (char *p = upper; *p; p++) *p = (char)toupper((unsigned char)*p);
	ensure_warm(sc);
	bbg_owner_id_invalidate_path(upper);
	assert(cache_read_opens(sc->folder, gid, NULL, NULL, NULL) == 1);
	if (!access(upper, F_OK)) {
		char upper_probe[640];
		assert(snprintf(upper_probe, sizeof upper_probe, "%s/CASE.TMP", upper) < (int)sizeof upper_probe);
		ensure_warm(sc);
		assert(bbfs_create(upper_probe, &bf) == BBFS_OK && bbfs_close(bf) == BBFS_OK);
		assert(unlink(upper_probe) == 0);
		assert(cache_read_opens(sc->folder, gid, NULL, NULL, NULL) == 1);
	}
}

typedef struct {
	const char *folder;
	const char *gid;
	unsigned char old_bytes[BBG_STRONG_MAX];
	unsigned char new_bytes[BBG_STRONG_MAX];
	size_t old_len, new_len;
	atomic_bool stop;
	atomic_int expect_state;    /* 0 = old, 1 = new, -1 = transition in progress (either valid) */
	atomic_uint reads;
	atomic_uint post_reads;
} race_ctx;

static void *race_reader(void *arg)
{
	race_ctx *r = arg;
	while (!atomic_load_explicit(&r->stop, memory_order_acquire)) {
		bool entered = bbg_owner_id_peek_enter();
		if (!entered) continue;
		/* Sample expected state BEFORE reading: once a write has returned, no read started after it may return stale bytes. */
		int expect = atomic_load_explicit(&r->expect_state, memory_order_acquire);
		unsigned char buf[BBG_STRONG_MAX];
		size_t n = 0;
		int rc = bbg_owner_id_read(r->gid, buf, &n);
		bbg_owner_id_peek_leave(entered);
		int expect_after = atomic_load_explicit(&r->expect_state, memory_order_acquire);
		if (rc == BBG_OWNER_ID_OK) {
			bool is_old = n == r->old_len && !memcmp(buf, r->old_bytes, n);
			bool is_new = n == r->new_len && !memcmp(buf, r->new_bytes, n);
			assert(is_old || is_new);
			if (expect == 0 && expect_after == 0) assert(is_old);
			if (expect == 1 && expect_after == 1) assert(is_new);
		}
		atomic_fetch_add_explicit(&r->reads, 1, memory_order_release);
		if (expect >= 0 && expect == expect_after)
			atomic_fetch_add_explicit(&r->post_reads, 1, memory_order_release);
	}
	return NULL;
}

static void check_two_thread_race(const sys_case *sc, const sys_case *other)
{
	char gid[600], other_gid[600];
	race_ctx r = {.folder = sc->folder, .gid = gid};
	assert(snprintf(gid, sizeof gid, "%s/game.id", sc->folder) < (int)sizeof gid);
	assert(snprintf(other_gid, sizeof other_gid, "%s/game.id", other->folder) < (int)sizeof other_gid);
	read_file_exact(gid, r.old_bytes, &r.old_len);
	read_file_exact(other_gid, r.new_bytes, &r.new_len);
	assert(r.old_len != r.new_len || memcmp(r.old_bytes, r.new_bytes, r.old_len) != 0);

	/* Warm old bytes, start concurrent reader, alternate safe_write(new/old) across several rounds.
	 * A dropped invalidation fails the post-write expect_state assertion; a removed cache lock fails under TSan. */
	ensure_warm(sc);
	atomic_store_explicit(&r.expect_state, 0, memory_order_release);
	pthread_t th;
	assert(pthread_create(&th, NULL, race_reader, &r) == 0);
	while (atomic_load_explicit(&r.reads, memory_order_acquire) < 20) sched_yield();
	for (int round = 0; round < 8; round++) {
		int target = (round & 1) ? 0 : 1;
		const unsigned char *bytes = target ? r.new_bytes : r.old_bytes;
		size_t blen = target ? r.new_len : r.old_len;
		safe_format_t fmt = {.size = blen};
		atomic_store_explicit(&r.expect_state, -1, memory_order_release);
		assert(safe_write(gid, &fmt, bytes, false));
		atomic_store_explicit(&r.post_reads, 0, memory_order_release);
		atomic_store_explicit(&r.expect_state, target, memory_order_release);
		while (atomic_load_explicit(&r.post_reads, memory_order_acquire) < 30) sched_yield();
	}
	atomic_store_explicit(&r.stop, true, memory_order_release);
	assert(pthread_join(th, NULL) == 0);

	unsigned char got[BBG_STRONG_MAX];
	size_t n = 0;
	int rc = 0;
	(void)cache_read_opens(sc->folder, gid, got, &n, &rc);
	assert(rc == BBG_OWNER_ID_OK && n == r.old_len && !memcmp(got, r.old_bytes, n));
	assert(measure_card_open(sc, NULL, NULL) == 0);   /* warmed by cache_read_opens above */
}

int main(int argc, char **argv)
{
	if (argc > 1 && !strcmp(argv[1], "--measure"))
		measure_only = true;
	char cwd[512], root[640];
	assert(getcwd(cwd, sizeof cwd) != NULL);
	assert(snprintf(root, sizeof root, "%s/bb-card-open-XXXXXX", cwd) < (int)sizeof root);
	assert(mkdtemp(root) != NULL);
	assert(chdir(root) == 0);
	mk_p(BB_PROGRESS_ROOT);
	assert(bbg_boot(BB_PROGRESS_ROOT));

	/* Create one settled folder-layout game for each system, plus a second NES game for switch tests. */
	nes_ctx nes = make_nes(1, "NES-CART-D445F698", "Super Mario Bros. (World)");
	nes_ctx nes2 = make_nes(2, "NES-CART-11223344", "Balloon Fight (USA)");
	gb_ctx gb = make_gb("GB3-0123456789ABCDEF0123456789", "GB-0123456789", "POKEMON-01234567", "Pokemon Crystal");
	gba_ctx gba = make_gba(3, "GBA-AABBCCDD", "BPEE-AABBCCDD", "Pokemon Emerald");
	ps1_ctx ps1 = {.save_name = "Crash Bandicoot (USA)"};

	sys_case cases[4] = {
		{.name = "nes", .open_job_a = nes_job_a, .open_job_b = nes_job_b, .start_game = nes_start, .ctx = &nes},
		{.name = "gb",  .open_job_a = gb_job_a,  .open_job_b = gb_job_b,  .start_game = gb_start,  .ctx = &gb},
		{.name = "gba", .open_job_a = gba_job_a, .open_job_b = gba_job_b, .start_game = gba_start, .ctx = &gba},
		{.name = "ps1", .open_job_a = ps1_job_a, .open_job_b = ps1_job_b, .start_game = ps1_start, .ctx = &ps1},
	};
	sys_case other = {.name = "nes2", .open_job_a = nes_job_a, .open_job_b = nes_job_b, .start_game = nes_start, .ctx = &nes2};

	/* Publish fresh folders (also tests publish_fill still verifies game.id on card). */
	game_id_filter[0] = 0;
	game_id_opens = 0;
	assert(cases[0].start_game(cases[0].ctx, cases[0].folder) == 1);
	bbp_session_end();
	assert(game_id_opens >= 1);   /* publish_fill verified freshly written game.id on disk */
	assert(other.start_game(other.ctx, other.folder) == 1);
	bbp_session_end();
	for (unsigned i = 1; i < 4; i++) {
		assert(cases[i].start_game(cases[i].ctx, cases[i].folder) == 1);
		bbp_session_end();
	}

	/* Measure card open game.id read counts for all 4 systems. */
	for (unsigned i = 0; i < 4; i++) {
		unsigned ja = 0, jb = 0;
		unsigned total = measure_card_open(&cases[i], &ja, &jb);
		printf("card-open game.id %s: job_a=%u job_b=%u total=%u\n", cases[i].name, ja, jb, total);
		fflush(stdout);
		if (!measure_only) {
			assert(total == 1);
			assert(ja == 1 && jb == 0);
		}
	}

	if (!measure_only) {
		for (unsigned i = 0; i < 4; i++)
			check_invalidations(&cases[i], &other);

		check_all_hooks_individually(&cases[0], &other);
		check_two_thread_race(&cases[0], &other);

		printf("card-open game.id: all 4 systems = 1 read per card open and all invalidations PASS\n");
	}
	return 0;
}
