/* Without a boot-time postcard_recover_toss_saves() walk across all moved game folders:
 * - read-only owner probes (Home/card/Save-slots peek/Setup count) fail closed while a real Toss journal is present;
 * - generic launch (bbp_route_game_folder create=true), Save-slots/Earlier-saves (bbp_visit_owner read_only=false),
 *   PlayStation settle (bbp_settle_owner), and known_live fallback recover under lease;
 * - Home's background Continue worker (bbp_continue_toss_recover) recovers ONLY the last-played game's folder on its
 *   own thread (including Slot 2/3 in a slot-managed folder) and offers Continue with the right Active slot without any
 *   shelf visit, while other threads and peek_only probes stay blocked;
 * - other moved games in the same system folder stay unaffected. */
#define _GNU_SOURCE
#include "../common/sd_mkdir.h"
#include "bb_gen.h"
#include "bb_move.h"
#include "bb_paths.h"
#include "bb_progress_owner.h"
#include "bb_slot_store.h"
#include "history.h"
#include "postcard_files.h"
#include "safefile.h"
#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <zlib.h>

void log_printf(const char *fmt, ...) { (void)fmt; }
bool breadbox_import_busy(void) { return false; }

enum { CUT_NONE = 0, CUT_BEFORE_COMMIT = 1, CUT_AFTER_COMMIT = 2 };
static int toss_cut_mode;
int __real_rename(const char *a, const char *b);
int __wrap_rename(const char *a, const char *b)
{
	bool commit = toss_cut_mode && strstr(b, ".toss-journal/committed") != NULL;
	if (commit && toss_cut_mode == CUT_BEFORE_COMMIT) _exit(42);
	int r = __real_rename(a, b);
	if (commit && toss_cut_mode == CUT_AFTER_COMMIT) _exit(42);
	return r;
}

typedef struct {
	unsigned char rec[36];
	char owner_hex[65];
	bbp_cartridge_owner check;
	bbp_game old;
	bbm_game move;
	bbp_folder_owner spec;
} game_fx;

static game_fx *active_visit_game;

static bbp_legacy_result always_present(void *ctx) { (void)ctx; return BBP_LEGACY_PRESENT; }

static int visit_shell_op(const char *path)
{
	(void)path;
	return bbp_earlier_saves(&active_visit_game->spec);
}

static int visit_job_ok(const bbg_game *owner, const bbp_game *game, void *ctx)
{
	(void)owner;
	(void)game;
	unsigned *hits = ctx;
	(*hits)++;
	return 7;
}

static void write_bytes(const char *path, const void *data, size_t n);

static int visit_make_slot2_active(const bbg_game *owner, const bbp_game *game, void *ctx)
{
	(void)ctx;
	char owner_path[640];
	unsigned char rec[4 + BBG_STRONG_MAX];
	uint32_t gen = 2;
	memcpy(rec, &gen, 4);
	memcpy(rec + 4, owner->strong, owner->strong_len);
	snprintf(owner_path, sizeof owner_path, "%s/Slot 2/" BB_SLOT_OWNER, game->progress_dir);
	write_bytes(owner_path, rec, 4 + owner->strong_len);
	bb_slot_manifest m = {0};
	assert(bb_slot_load(owner, &m) == BBG_OK);
	bb_slot_record r2 = {.generation = gen, .seconds = 3600, .name = "Second run"};
	assert(bb_slot_publish(owner, 2, m.revision, 0, &r2, false) == BBG_OK);
	assert(bb_slot_load(owner, &m) == BBG_OK);
	assert(bb_slot_select(owner, 2, r2.generation, m.revision) == BBG_OK);
	return 1;
}

static void init_fx(game_fx *g, const char *title, const char *key, const char *tag, unsigned seed)
{
	memset(g, 0, sizeof *g);
	for (unsigned i = 0; i < 32; i++) g->rec[i] = (unsigned char)(seed + i);
	uint32_t crc = (uint32_t)crc32(0, g->rec, 32);
	memcpy(g->rec + 32, &crc, 4);
	bbp_owner_hex(g->rec, g->owner_hex);
	g->check = (bbp_cartridge_owner){g->rec, 0};
	g->old = (bbp_game){.system = "gba", .key = key, .history_key = key};
	g->move = (bbm_game){.old = &g->old, .dest_history_key = g->owner_hex, .settings_in_config = true};
	g->spec = (bbp_folder_owner){
		.system_folder = "Game Boy Advance", .title = title, .tag = tag,
		.owner_record = g->rec, .owner_bytes = sizeof g->rec,
		.verify = bbp_verify_cartridge_owner, .context = &g->check, .move = &g->move,
	};
}

static void mkparents(const char *path)
{
	char buf[1024];
	snprintf(buf, sizeof buf, "%s", path);
	for (char *p = buf + 1; *p; p++) {
		if (*p != '/') continue;
		*p = 0;
		mkdir(buf, 0700);
		*p = '/';
	}
}

static void write_bytes(const char *path, const void *data, size_t n)
{
	mkparents(path);
	FILE *f = fopen(path, "wb");
	assert(f && fwrite(data, 1, n, f) == n && !fclose(f));
}

static bool file_eq(const char *path, const char *want, size_t n)
{
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	char buf[256];
	assert(n <= sizeof buf);
	size_t got = fread(buf, 1, sizeof buf, f);
	fclose(f);
	return got == n && !memcmp(buf, want, n);
}

static bool exists(const char *path)
{
	struct stat st;
	return lstat(path, &st) == 0;
}

/* Produce a real production Toss journal by cutting postcard_archive(..., remove_slot=true) in a child process. */
static void plant_real_toss_cut(const char *slot_path, const char *group, const char *payload, size_t len, int where)
{
	write_bytes(slot_path, payload, len);
	pid_t pid = fork();
	assert(pid >= 0);
	if (!pid) {
		safe_format_t fmt = {.size = len};
		toss_cut_mode = where;
		(void)postcard_archive(slot_path, &fmt, group, ".state", HIST_DELETE, NULL, true);
		_exit(1);
	}
	int status = 0;
	assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 42);
	char jdir[640];
	snprintf(jdir, sizeof jdir, "%s.toss-journal", slot_path);
	assert(exists(jdir));
}

typedef struct {
	const bbp_folder_owner *spec;
	bbp_route_result res;
} other_thread_ctx;

static void *other_thread_probe(void *arg)
{
	other_thread_ctx *c = arg;
	char probe[512];
	c->res = bbp_route_game_folder(probe, sizeof probe, c->spec, always_present, NULL, false);
	return NULL;
}

int main(void)
{
	assert(!__real_mkdir("sdmc:", 0700));
	mkdir("sdmc:/3ds", 0700);
	mkdir(BBP_ROOT, 0700);

	game_fx aw, bw;
	init_fx(&aw, "Advance Wars (USA) (Rev 1)", "gb3-AWRE0123456789ABCDEF", "AWRE-S47ZT9GP", 0x41);
	init_fx(&bw, "Bookworm (USA)", "gb3-BKWE0123456789ABCDEF", "BKWE-GG1N8KCD", 0x61);
	active_visit_game = &aw;

	char old_sav[512], aw_dir[512], bw_dir[512], probe[512], receipts[BBG_PATH], group1[128], group2[128], group3[128];
	bbp_path(old_sav, sizeof old_sav, BBP_BATTERY, &aw.old, 0, NULL);
	write_bytes(old_sav, "advance-wars-bat", 16);
	assert(bbp_route_game_folder(aw_dir, sizeof aw_dir, &aw.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
	bbp_session_end();

	bbp_path(old_sav, sizeof old_sav, BBP_BATTERY, &bw.old, 0, NULL);
	write_bytes(old_sav, "bookworm-bat", 12);
	assert(bbp_route_game_folder(bw_dir, sizeof bw_dir, &bw.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
	bbp_session_end();

	snprintf(group1, sizeof group1, "gba-%s-1", aw.owner_hex);
	snprintf(group2, sizeof group2, "gba-%s-2", aw.owner_hex);
	snprintf(group3, sizeof group3, "gba-%s-3", aw.owner_hex);

	/* 1. Real before-commit cut: NO boot walk; read-only probes fail closed; sibling unaffected; generic launch recovers. */
	static const char p1[] = "advance-wars-postcard-2-before-commit";
	char slot_file[600], jdir[640];
	snprintf(slot_file, sizeof slot_file, "%s/Slot 1/Postcard 2.state", aw_dir);
	snprintf(jdir, sizeof jdir, "%s.toss-journal", slot_file);
	plant_real_toss_cut(slot_file, group1, p1, sizeof p1 - 1, CUT_BEFORE_COMMIT);

	bool pending = false;
	unsigned hits = 0;
	assert(bbp_route_game_folder(probe, sizeof probe, &aw.spec, always_present, NULL, false) == BBP_ROUTE_BLOCKED);
	assert(bbp_visit_owner(visit_shell_op, "aw.gba", visit_job_ok, &hits, true) == -1 && hits == 0);
	assert(bbp_count_owner(&aw.spec, receipts, &pending) == 1 && pending);
	assert(bbp_route_game_folder(probe, sizeof probe, &bw.spec, always_present, NULL, false) == BBP_ROUTE_NEW);

	assert(bbp_route_game_folder(probe, sizeof probe, &aw.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
	bbp_session_end();
	assert(!exists(jdir) && file_eq(slot_file, p1, sizeof p1 - 1) && !postcard_has_pending_toss(aw_dir));
	assert(bbp_route_game_folder(probe, sizeof probe, &aw.spec, always_present, NULL, false) == BBP_ROUTE_NEW);
	assert(bbp_visit_owner(visit_shell_op, "aw.gba", visit_job_ok, &hits, true) == 7 && hits == 1);
	assert(bbp_count_owner(&aw.spec, receipts, &pending) == 1 && !pending);

	/* 2. Real after-commit cut: NO boot walk; Save-slots/Earlier-saves write visit finishes Toss with backup intact. */
	static const char p2[] = "advance-wars-postcard-3-after-commit";
	snprintf(slot_file, sizeof slot_file, "%s/Slot 1/Postcard 3.state", aw_dir);
	snprintf(jdir, sizeof jdir, "%s.toss-journal", slot_file);
	plant_real_toss_cut(slot_file, group1, p2, sizeof p2 - 1, CUT_AFTER_COMMIT);

	assert(bbp_visit_owner(visit_shell_op, "aw.gba", visit_job_ok, &hits, true) == -1 && hits == 1);
	assert(bbp_route_game_folder(probe, sizeof probe, &aw.spec, always_present, NULL, false) == BBP_ROUTE_BLOCKED);
	assert(bbp_visit_owner(visit_shell_op, "aw.gba", visit_job_ok, &hits, false) == 7 && hits == 2);
	assert(!exists(jdir) && !exists(slot_file) && !postcard_has_pending_toss(aw_dir));
	hist_entry_t entries[4];
	int nentries = history_list(group1, false, entries, 4);
	assert(nentries >= 1 && file_eq(entries[0].path, p2, sizeof p2 - 1));

	/* 3. PlayStation start engine (bbp_settle_owner) on both before-commit and after-commit cuts. */
	static const char p3[] = "ps1-settle-before-commit-bytes";
	snprintf(slot_file, sizeof slot_file, "%s/Slot 1/Postcard 4.state", aw_dir);
	snprintf(jdir, sizeof jdir, "%s.toss-journal", slot_file);
	plant_real_toss_cut(slot_file, group1, p3, sizeof p3 - 1, CUT_BEFORE_COMMIT);
	bool moved = false;
	assert(bbp_settle_owner(&aw.spec, probe, sizeof probe, &moved) == 1 && moved && !strcmp(probe, aw_dir));
	assert(!exists(jdir) && file_eq(slot_file, p3, sizeof p3 - 1) && !postcard_has_pending_toss(aw_dir));

	static const char p4[] = "ps1-settle-after-commit-bytes";
	snprintf(slot_file, sizeof slot_file, "%s/Slot 1/Postcard 5.state", aw_dir);
	snprintf(jdir, sizeof jdir, "%s.toss-journal", slot_file);
	plant_real_toss_cut(slot_file, group1, p4, sizeof p4 - 1, CUT_AFTER_COMMIT);
	moved = false;
	assert(bbp_settle_owner(&aw.spec, probe, sizeof probe, &moved) == 1 && moved && !strcmp(probe, aw_dir));
	assert(!exists(jdir) && !exists(slot_file) && !postcard_has_pending_toss(aw_dir));

	/* 4. known_live shortcut: read-only fast check misses on pending Toss and falls through to settle. */
	static const char p5[] = "known-live-fallback-postcard";
	snprintf(slot_file, sizeof slot_file, "%s/Slot 1/Postcard 6.state", aw_dir);
	snprintf(jdir, sizeof jdir, "%s.toss-journal", slot_file);
	plant_real_toss_cut(slot_file, group1, p5, sizeof p5 - 1, CUT_BEFORE_COMMIT);
	aw.spec.known_live = aw_dir;
	assert(bbp_route_game_folder(probe, sizeof probe, &aw.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
	aw.spec.known_live = NULL;
	bbp_session_end();
	assert(!exists(jdir) && file_eq(slot_file, p5, sizeof p5 - 1) && !postcard_has_pending_toss(aw_dir));

	/* 5. Slot-managed folder (Slots.ini Active = Slot 2) + Home Continue background recovery without any shelf visit. */
	assert(bbp_visit_owner(visit_shell_op, "aw.gba", visit_make_slot2_active, NULL, false) == 1);
	char slot2_cont[600], slot2_pc[600], slot2_jdir[640], slot3_pc[600], slot3_jdir[640];
	snprintf(slot2_cont, sizeof slot2_cont, "%s/Slot 2/Continue.state", aw_dir);
	snprintf(slot2_pc, sizeof slot2_pc, "%s/Slot 2/Postcard 2.state", aw_dir);
	snprintf(slot2_jdir, sizeof slot2_jdir, "%s.toss-journal", slot2_pc);
	snprintf(slot3_pc, sizeof slot3_pc, "%s/Slot 3/Postcard 1.state", aw_dir);
	snprintf(slot3_jdir, sizeof slot3_jdir, "%s.toss-journal", slot3_pc);
	write_bytes(slot2_cont, "slot-2-continue-bytes", 21);

	static const char p6[] = "slot2-before-commit-postcard";
	static const char p7[] = "slot3-after-commit-postcard";
	plant_real_toss_cut(slot2_pc, group2, p6, sizeof p6 - 1, CUT_BEFORE_COMMIT);
	plant_real_toss_cut(slot3_pc, group3, p7, sizeof p7 - 1, CUT_AFTER_COMMIT);

	/* Ordinary read-only fails closed; peek_only and another thread STILL fail closed while armed. */
	assert(bbp_route_game_folder(probe, sizeof probe, &aw.spec, always_present, NULL, false) == BBP_ROUTE_BLOCKED);
	bbp_continue_toss_recover(true);
	aw.spec.peek_only = true;
	assert(bbp_route_game_folder(probe, sizeof probe, &aw.spec, always_present, NULL, false) == BBP_ROUTE_BLOCKED);
	aw.spec.peek_only = false;

	other_thread_ctx ot = {.spec = &aw.spec, .res = BBP_ROUTE_NEW};
	pthread_t th;
	assert(!pthread_create(&th, NULL, other_thread_probe, &ot));
	assert(!pthread_join(th, NULL));
	assert(ot.res == BBP_ROUTE_BLOCKED);
	assert(exists(slot2_jdir) && exists(slot3_jdir));

	/* Home Continue worker recovers this last-played game's folder and offers Continue with Slot 2 without any shelf visit. */
	assert(bbp_route_game_folder(probe, sizeof probe, &aw.spec, always_present, NULL, false) == BBP_ROUTE_NEW);
	bbp_continue_toss_recover(false);
	assert(!strcmp(probe, aw_dir) && !exists(slot2_jdir) && !exists(slot3_jdir));
	assert(file_eq(slot2_pc, p6, sizeof p6 - 1) && !exists(slot3_pc));
	assert(!postcard_has_pending_toss(aw_dir));
	bb_slot_manifest m = {0};
	assert(bbp_slot_peek(aw_dir, &m) && bb_slot_active(&m) == 2);
	assert(file_eq(slot2_cont, "slot-2-continue-bytes", 21));

	puts("toss_on_use: real cuts, launch, visit, bbp_settle_owner, known_live, Slot 2/3 & Home Continue background recovery PASS");
	return 0;
}
