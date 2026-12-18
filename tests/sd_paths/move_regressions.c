/* Save migration and launch regressions for legacy saves, interrupted moves, and recovery.
 * Covers save ownership, conflict prompts, and restore and naming behavior. */
#define _GNU_SOURCE
#include "../common/sd_mkdir.h"
#include "../common/fat_card.h"
#include "../common/save_name.h"
#include "bb_controls.h"
#include "bb_move.h"
#include "../../app/services/bb_owner_readers.h"
#include "bb_paths.h"
#include "bb_progress_files.h"
#include "bb_progress_owner.h"
#include "bb_slots.h"
#include "bb_state_disk.h"
#include "bb_system.h"
#include "history.h"
#include "postcard_files.h"
#include "question_text.h"
#include "safefile.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <stddef.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <utime.h>
#include <zlib.h>

void log_printf(const char *format, ...) { (void)format; }

static bool fail_moving_rename;
static bool fail_receipt_rename;
static unsigned fail_nth_rename;
static unsigned rename_count;
int __real_rename(const char *oldpath, const char *newpath);
int __wrap_rename(const char *oldpath, const char *newpath)
{
	rename_count++;
	if (fail_nth_rename && rename_count == fail_nth_rename) {
		errno = EIO;
		return -1;
	}
	if (fail_moving_rename && strstr(newpath, "-next")) {
		errno = EIO;
		return -1;
	}
	if (fail_receipt_rename && strstr(newpath, BBM_RECEIPT)) {
		errno = EIO;
		return -1;
	}
	return __real_rename(oldpath, newpath);
}

/* Directory opens while counting: how many, and whether any left the system folders the new layout owns. */
static bool counting_opens;
static unsigned dir_opens, system_opens, slot_opens, foreign_opens;
DIR *__real_opendir(const char *name);
DIR *__wrap_opendir(const char *name)
{
	if (counting_opens) {
		dir_opens++;
		const char *rest = !strncmp(name, BB_PROGRESS_ROOT "/", sizeof BB_PROGRESS_ROOT) ? name + sizeof BB_PROGRESS_ROOT : NULL;
		bool owned = false;
		for (const char *sys = BBP_SYSTEM_FOLDERS; rest && *sys; sys += strlen(sys) + 1) {
			size_t n = strlen(sys);
			if (strncmp(rest, sys, n) || (rest[n] && rest[n] != '/')) continue;
			owned = true;
			if (!rest[n]) system_opens++;
			else {
				const char *slot = strrchr(rest + n, '/');
				if (slot && !strncmp(slot, "/Slot ", 6) && slot[6] >= '1' && slot[6] <= '3' && !slot[7] &&
				    strchr(rest + n + 1, '/') == slot)
					slot_opens++;
				else
					foreign_opens++;   /* an owned folder, but not a system or Slot folder: not the walk's business */
			}
		}
		if (!owned) foreign_opens++;
	}
	return __real_opendir(name);
}

/* bbfs_posix.c renames without replacing (renameat2): the same faults, and a failed commit of a whole swap. */
static bool cut_after_receipt_preimage;
static bool cut_after_commit, fail_install;
int __real_renameat2(int fa, const char *oldpath, int fb, const char *newpath, unsigned flags);
int __wrap_renameat2(int fa, const char *oldpath, int fb, const char *newpath, unsigned flags)
{
	if (cut_after_receipt_preimage && strstr(newpath, BBM_RECEIPT ".o-")) {
		int r = __real_renameat2(fa, oldpath, fb, newpath, flags);
		_exit(r ? 43 : 42);                         /* the power goes right after Keep's commit rename */
	}
	if (fail_install && strstr(oldpath, "-next") && !strstr(newpath, "/.gen-")) {
		errno = EIO;                                    /* the install after the commit fails (R2 / N3) */
		return -1;
	}
	if (cut_after_commit && strstr(newpath, "-next")) {
		int r = __real_renameat2(fa, oldpath, fb, newpath, flags);
		_exit(r ? 43 : 42);                         /* the power goes right after a swap's commit (C) */
	}
	rename_count++;
	if ((fail_nth_rename && rename_count == fail_nth_rename) || (fail_moving_rename && strstr(newpath, "-next")) ||
	    (fail_receipt_rename && (strstr(newpath, BBM_RECEIPT) || strstr(newpath, "-next")))) {
		errno = EIO;
		return -1;
	}
	return __real_renameat2(fa, oldpath, fb, newpath, flags);
}

static void mkparents(const char *path)
{
	char buf[512];
	snprintf(buf, sizeof buf, "%s", path);
	for (char *p = buf + 1; *p; p++)
		if (*p == '/') { *p = 0; mkdir(buf, 0700); *p = '/'; }
}

static void write_bytes(const char *path, const void *data, size_t n)
{
	mkparents(path);
	FILE *f = fopen(path, "wb");
	assert(f && fwrite(data, 1, n, f) == n && !fclose(f));
}

static void write_str(const char *path, const char *s)
{
	write_bytes(path, s, strlen(s));
}

static bool read_eq(const char *path, const void *want, size_t n)
{
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	unsigned char *buf = malloc(n + 1);
	size_t got = buf ? fread(buf, 1, n + 1, f) : 0;
	fclose(f);
	bool ok = buf && got == n && !memcmp(buf, want, n);
	free(buf);
	return ok;
}

static void fill_pattern(unsigned char *buf, size_t n, unsigned seed)
{
	for (size_t i = 0; i < n; i++) buf[i] = (unsigned char)((seed * 31u + i * 7u + (i >> 8)) & 255u);
}

static bbp_legacy_result always_present(void *ctx) { (void)ctx; return BBP_LEGACY_PRESENT; }
static bbp_legacy_result always_clear(void *ctx) { (void)ctx; return BBP_LEGACY_CLEAR; }

typedef struct {
	unsigned char rec[36];
	char owner_hex[65];
	bbp_cartridge_owner check;
	bbp_game old;
	bbm_game move;
	bbp_folder_owner spec;
} game_fx;

static void init_fx(game_fx *g, const char *sys, const char *sys_folder, const char *title,
                    const char *key, const char *tag, unsigned seed, bool settings_in_config)
{
	memset(g, 0, sizeof *g);
	for (unsigned i = 0; i < 32; i++) g->rec[i] = (unsigned char)(seed + i);
	uint32_t crc = (uint32_t)crc32(0, g->rec, 32);
	memcpy(g->rec + 32, &crc, 4);
	bbp_owner_hex(g->rec, g->owner_hex);
	g->check = (bbp_cartridge_owner){g->rec, 0};
	g->old = (bbp_game){.system = sys, .key = key, .history_key = !strcmp(sys, "gba") ? key : NULL};
	g->move = (bbm_game){.old = &g->old, .dest_history_key = g->owner_hex, .settings_in_config = settings_in_config};
	g->spec = (bbp_folder_owner){
		.system_folder = sys_folder, .title = title, .tag = tag,
		.owner_record = g->rec, .owner_bytes = sizeof g->rec,
		.verify = bbp_verify_cartridge_owner, .context = &g->check, .move = &g->move
	};
}

static unsigned failures;
static void check_finding(const char *id, bool ok, const char *detail)
{
	if (ok) printf("PASS %s: %s\n", id, detail);
	else { printf("FAIL %s: %s\n", id, detail); failures++; }
}

static bbm_legacy_choice rr_choice_ans = BBM_CHOICE_USE_OLDER;
static unsigned rr_choice_calls;
static bbm_legacy_choice rr_choice_cb(const bbm_legacy_choice_info *info, void *ctx)
{
	(void)info; (void)ctx;
	rr_choice_calls++;
	return rr_choice_ans;
}

static void write_gba_v2_state(const char *path, size_t payload_sz, unsigned seed)
{
	size_t total = sizeof(bb_state_header) + payload_sz + BB_STATE_OWNER_BYTES;
	unsigned char *buf = malloc(total);
	assert(buf);
	unsigned char *pay = buf + sizeof(bb_state_header);
	fill_pattern(pay, payload_sz, seed);
	bb_state_header h = {
		.version = 2, .bytes = (uint32_t)payload_sz, .identity = 0x11223344u,
		.content_bytes = 4 * 1024 * 1024, .crc = (uint32_t)crc32(0, pay, (uInt)payload_sz)
	};
	memcpy(h.magic, "BBGBAST1", 8);
	memcpy(buf, &h, sizeof h);
	memset(pay + payload_sz, (int)(seed & 0xffu), BB_STATE_OWNER_BYTES);
	write_bytes(path, buf, total);
	free(buf);
}

/* F1: interrupted whole-generation swap (persistent rename failure + cut at every rename) must BLOCK and keep primary intact. */
static void test_f1(void)
{
	bbm_set_legacy_choice_handler(rr_choice_cb, NULL);
	rr_choice_ans = BBM_CHOICE_USE_OLDER;
	game_fx g;
	init_fx(&g, "gba", "Game Boy Advance", "F1Game", "gb3-F1GAME1111111111111", "F1GM-11111111", 0x11, true);
	char old_sav[300], folder[512], new_sav[560];
	bbp_path(old_sav, sizeof old_sav, BBP_BATTERY, &g.old, 0, NULL);
	write_str(old_sav, "battery-v1-initial");
	assert(bbp_route_game_folder(folder, sizeof folder, &g.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
	bbt_save_path(new_sav, sizeof new_sav, folder);
	assert(read_eq(new_sav, "battery-v1-initial", 18));

	/* (a) The swap's commit rename fails: must BLOCK with the live generation untouched. */
	write_str(old_sav, "battery-v2-from-095");
	fail_moving_rename = true;
	char out[512];
	bbp_route_result r = bbp_route_game_folder(out, sizeof out, &g.spec, always_present, NULL, true);
	fail_moving_rename = false;
	bool primary_alive = read_eq(new_sav, "battery-v1-initial", 18);

	/* (b) Fault at every single rename point (1..8): each failed attempt BLOCKS with primary intact, retry succeeds. */
	bool cut_ok = true;
	for (unsigned k = 1; k <= 8; k++) {
		char ver[32];
		snprintf(ver, sizeof ver, "battery-v3-step-%02u", k);
		write_str(old_sav, ver);
		rename_count = 0;
		fail_nth_rename = k;
		bbp_route_result cr = bbp_route_game_folder(out, sizeof out, &g.spec, always_present, NULL, true);
		fail_nth_rename = 0;
		/* a failed rename before the commit leaves the live folder; after it, the next route finishes the swap */
		if (cr != BBP_ROUTE_NEW && cr != BBP_ROUTE_BLOCKED) cut_ok = false;
		/* Retry without fault must complete cleanly to the new bytes. */
		if (bbp_route_game_folder(out, sizeof out, &g.spec, always_present, NULL, true) != BBP_ROUTE_NEW) cut_ok = false;
		if (!read_eq(new_sav, ver, strlen(ver))) cut_ok = false;
	}
	bbm_set_legacy_choice_handler(NULL, NULL);

	check_finding("F1", r == BBP_ROUTE_BLOCKED && primary_alive && cut_ok,
		"whole-swap rename failure BLOCKS launch with primary intact, and every rename cut point recovers cleanly");
}

/* F2: strict BBMOVE3 receipt verification (short .tmp, zeroed-after-magic, foreign owner, junk family, missing dest, occupied family dir). */
static void test_f2(void)
{
	/* (a) Short .tmp receipt must not count as a verified receipt. */
	const char *tmp_dir = BB_PROGRESS_ROOT "/Game Boy Advance/F2Tmp [F2TP-11111111]";
	char p[512];
	snprintf(p, sizeof p, "%s/" BBM_RECEIPT ".tmp", tmp_dir);
	write_str(p, "BB");
	bool ok_tmp = bbm_receipt_state(tmp_dir) != 1;

	/* (b) Zeroed-after-magic receipt (both BBMOVE2 and BBMOVE3) must fail verify. */
	const char *zero_dir = BB_PROGRESS_ROOT "/Game Boy Advance/F2Zero [F2ZR-11111111]";
	unsigned char zbuf[12288] = {0};
	memcpy(zbuf, "BBMOVE3\n", 8);
	snprintf(p, sizeof p, "%s/game.id", zero_dir);
	write_str(p, "dummy-owner-id-bytes");
	snprintf(p, sizeof p, "%s/" BBM_RECEIPT, zero_dir);
	write_bytes(p, zbuf, sizeof zbuf);
	unsigned files = 99;
	bool ok_zero = bbm_receipt_state(zero_dir) != 1 && !bbm_count_receipt(zero_dir, false, &files);

	/* (c) Junk Drawings/moved.id must not switch bbp_drawings_dir() at boot. */
	write_str(BBP_DRAWINGS_NEW_DIR "/" BBM_RECEIPT, "junk");
	bbp_families_use(false, false);
	bbp_families_start();
	bool ok_junk_family = !strcmp(bbp_drawings_dir(), BBP_DOODLES_DIR);
	unlink(BBP_DRAWINGS_NEW_DIR "/" BBM_RECEIPT);
	rmdir(BBP_DRAWINGS_NEW_DIR);

	/* (d) Foreign-owner receipt copied from Game A into Game B must be rejected. */
	game_fx ga, gb;
	init_fx(&ga, "gba", "Game Boy Advance", "F2OwnerA", "gb3-F2OWNA1111111111111", "F2OA-11111111", 0x20, true);
	init_fx(&gb, "gba", "Game Boy Advance", "F2OwnerB", "gb3-F2OWNB1111111111111", "F2OB-11111111", 0x21, true);
	char sav_a[300], dir_a[512], dir_b[512], rcpt_a[560], rcpt_b[560];
	bbp_path(sav_a, sizeof sav_a, BBP_BATTERY, &ga.old, 0, NULL);
	write_str(sav_a, "owner-a-battery");
	assert(bbp_route_game_folder(dir_a, sizeof dir_a, &ga.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
	assert(bbp_route_game_folder(dir_b, sizeof dir_b, &gb.spec, always_clear, NULL, true) == BBP_ROUTE_NEW);
	snprintf(rcpt_a, sizeof rcpt_a, "%s/" BBM_RECEIPT, dir_a);
	snprintf(rcpt_b, sizeof rcpt_b, "%s/" BBM_RECEIPT, dir_b);
	FILE *fa = fopen(rcpt_a, "rb");
	unsigned char rbytes[12288];
	assert(fa && fread(rbytes, 1, sizeof rbytes, fa) == sizeof rbytes && !fclose(fa));
	write_bytes(rcpt_b, rbytes, sizeof rbytes);
	bool ok_foreign = bbm_receipt_state(dir_b) != 1;

	/* (e) A battery gone from a settled folder is the save service's matter (its seal), not the route's: the folder
	 * still routes and the old location is untouched. */
	game_fx g;
	init_fx(&g, "gba", "Game Boy Advance", "F2Missing", "gb3-F2MISS1111111111111", "F2MS-11111111", 0x22, true);
	char old_sav[300], folder[512], new_sav[560];
	bbp_path(old_sav, sizeof old_sav, BBP_BATTERY, &g.old, 0, NULL);
	write_str(old_sav, "battery-original-bytes");
	assert(bbp_route_game_folder(folder, sizeof folder, &g.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
	bbt_save_path(new_sav, sizeof new_sav, folder);
	assert(!unlink(new_sav));
	char out[512];
	bbp_route_result r = bbp_route_game_folder(out, sizeof out, &g.spec, always_present, NULL, true);
	bool ok_missing = (r == BBP_ROUTE_NEW) && read_eq(old_sav, "battery-original-bytes", 22);

	/* (f) Global family destination already holding player files with missing receipt must refuse overwrite. */
	write_str(BBP_DOODLES_DIR "/00000001.bbd", "old-drawing");
	write_str(BBP_DRAWINGS_NEW_DIR "/00000001.bbd", "player-edited-drawing");
	unsigned left = bbp_families_move(NULL, NULL);
	bool ok_no_clobber = (left >= 1) && read_eq(BBP_DRAWINGS_NEW_DIR "/00000001.bbd", "player-edited-drawing", 21);
	unlink(BBP_DRAWINGS_NEW_DIR "/00000001.bbd");
	rmdir(BBP_DRAWINGS_NEW_DIR);
	unlink(BBP_DOODLES_DIR "/00000001.bbd");

	check_finding("F2", ok_tmp && ok_zero && ok_junk_family && ok_foreign && ok_missing && ok_no_clobber,
		"strict BBMOVE3 rejects short .tmp, zeroed, junk, foreign owner; restores missing dest; refuses family overwrite");
}

/* F3: whole-game ask-once (unanswered holds, keep-current leaves the older side where it is & never re-asks,
 * >256KiB equal-stamp detected, use-older swaps whole generation, repeated failed receipts don't duplicate backups). */
static void test_f3(void)
{
	game_fx g;
	init_fx(&g, "gba", "Game Boy Advance", "F3Merge", "gb3-F3MERG1111111111111", "F3MG-11111111", 0x33, true);
	char old_sav[300], old_st[300], folder[512], new_sav[560], new_st[560];
	bbp_path(old_sav, sizeof old_sav, BBP_BATTERY, &g.old, 0, NULL);
	bbp_path(old_st, sizeof old_st, BBP_POSTCARD, &g.old, 0, "");
	write_str(old_sav, "save-A-base");
	size_t big_sz = 300 * 1024;
	write_gba_v2_state(old_st, big_sz, 1);
	struct utimbuf fixed_t = {.actime = 1700000000, .modtime = 1700000000};
	utime(old_st, &fixed_t);

	assert(bbp_route_game_folder(folder, sizeof folder, &g.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
	bbt_save_path(new_sav, sizeof new_sav, folder);
	snprintf(new_st, sizeof new_st, "%s/Slot 1/Postcard 1.state", folder);
	char bdir[560], out[512];
	snprintf(bdir, sizeof bdir, "%s/gba-%s-1", BBP_PROGRESS_BACKUPS_DIR, g.owner_hex);

	/* (a) Both sides edited (and old backdated to year 2020): unanswered holds; KEEP_CURRENT keeps 0.9.6,
	 * archives older side as ONE dated whole-game group, and does NOT re-ask on next launch! */
	write_str(new_sav, "save-C-new-096");
	assert(bbm_battery_seal_write(new_sav));
	write_str(old_sav, "save-B-old-095");
	struct utimbuf older_t = {.actime = 1580000000, .modtime = 1580000000};
	utime(old_sav, &older_t);
	bbm_set_legacy_choice_handler(NULL, NULL);
	bool ok_hold = (bbp_route_game_folder(out, sizeof out, &g.spec, always_present, NULL, true) == BBP_ROUTE_BLOCKED);

	rr_choice_calls = 0; rr_choice_ans = BBM_CHOICE_KEEP_CURRENT;
	bbm_set_legacy_choice_handler(rr_choice_cb, NULL);
	assert(bbp_route_game_folder(out, sizeof out, &g.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
	bbm_whole_backup wl[8];
	int wn = bbm_whole_backup_list(folder, &g.move, wl, 8);
	char arch_sav[640];
	bbt_save_path(arch_sav, sizeof arch_sav, wn > 0 ? wl[0].path : "");
	(void)arch_sav; (void)bdir;   /* Keep this one: no copy of the older side, it stays where it is */
	bool ok_both = ok_hold && rr_choice_calls == 1 && wn == 0 &&
		read_eq(new_sav, "save-C-new-096", 14) && read_eq(old_sav, "save-B-old-095", 14) &&
		bbp_route_game_folder(out, sizeof out, &g.spec, always_present, NULL, true) == BBP_ROUTE_NEW &&
		rr_choice_calls == 1;

	/* (b) Large file >256KiB edited on old side with IDENTICAL size & mtime -> detected, USE_OLDER swaps whole gen! */
	write_gba_v2_state(old_st, big_sz, 2);
	utime(old_st, &fixed_t);
	rr_choice_calls = 0; rr_choice_ans = BBM_CHOICE_USE_OLDER;
	assert(bbp_route_game_folder(out, sizeof out, &g.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
	bool ok_large = (rr_choice_calls == 1) && read_eq(new_sav, "save-B-old-095", 14);

	/* (c) A deletion on the old side alone is no older copy's play: no question, the 0.9.6
	 * copy stays. */
	assert(!unlink(old_st));
	rr_choice_calls = 0; rr_choice_ans = BBM_CHOICE_USE_OLDER;
	assert(bbp_route_game_folder(out, sizeof out, &g.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
	bool ok_del = (rr_choice_calls == 0) && access(new_st, F_OK) == 0;

	/* (d) Repeated failed receipt writes must NOT duplicate whole-game backup groups. */
	game_fx g2;
	init_fx(&g2, "gba", "Game Boy Advance", "F3Retry", "gb3-F3RTRY1111111111111", "F3RT-11111111", 0x34, true);
	char s2_old[300], f2[512], s2_new[560], bdir2[560];
	bbp_path(s2_old, sizeof s2_old, BBP_BATTERY, &g2.old, 0, NULL);
	write_str(s2_old, "orig-base-data");
	assert(bbp_route_game_folder(f2, sizeof f2, &g2.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
	bbt_save_path(s2_new, sizeof s2_new, f2);
	snprintf(bdir2, sizeof bdir2, "%s/gba-%s-1", BBP_PROGRESS_BACKUPS_DIR, g2.owner_hex);
	write_str(s2_old, "updated-095-data");
	rr_choice_ans = BBM_CHOICE_USE_OLDER;
	fail_receipt_rename = true;
	assert(bbp_route_game_folder(out, sizeof out, &g2.spec, always_present, NULL, true) == BBP_ROUTE_BLOCKED);
	assert(bbp_route_game_folder(out, sizeof out, &g2.spec, always_present, NULL, true) == BBP_ROUTE_BLOCKED);
	fail_receipt_rename = false;
	assert(bbp_route_game_folder(out, sizeof out, &g2.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
	int wn2 = bbm_whole_backup_list(f2, &g2.move, wl, 8);
	char arch2[640];
	bbt_save_path(arch2, sizeof arch2, wn2 > 0 ? wl[0].path : "");
	(void)bdir2;
	bool ok_retry = read_eq(s2_new, "updated-095-data", 16) && wn2 == 1 && read_eq(arch2, "orig-base-data", 14);
	bbm_set_legacy_choice_handler(NULL, NULL);

	check_finding("F3", ok_both && ok_large && ok_del && ok_retry,
		"whole-game ask-once holds unanswered, archives unchosen side as one dated group, detects >256KiB same-stamp, a deletion alone asks nothing, dedups retries");
}

/* F5: released GBA (backups/<save-id>) and NES (backups/nes-<key>) migrated atomically and visible to live history_list. */
static void test_f5(void)
{
	game_fx g;
	init_fx(&g, "gba", "Game Boy Advance", "F5Backup", "gb3-F5BACK1111111111111", "F5BK-11111111", 0x55, true);
	char old_sav[300], old_bak[360], folder[512];
	bbp_path(old_sav, sizeof old_sav, BBP_BATTERY, &g.old, 0, NULL);
	write_str(old_sav, "bat-live-v1");
	snprintf(old_bak, sizeof old_bak, "%s/%s/00000001-save-1700000000.sav", BBP_BACKUPS_DIR, g.old.key);
	write_str(old_bak, "bat-backup-v0");
	assert(bbp_route_game_folder(folder, sizeof folder, &g.spec, always_present, NULL, true) == BBP_ROUTE_NEW);

	bbp_game live = {.system = "gba", .key = g.old.key, .history_key = g.owner_hex, .progress_dir = folder};
	char live_key[300];
	assert(bbp_backup_key(live_key, sizeof live_key, &live) > 0);
	hist_entry_t list[16];
	int n = history_list(live_key, false, list, 16);
	bool found_gba = false;
	for (int i = 0; i < n; i++)
		if (read_eq(list[i].path, "bat-backup-v0", 13)) found_gba = true;

	/* NES too: backups/nes-NES-CART-F5000001 -> Saves/Backups/nes-<64HEX>-1. */
	game_fx nes;
	init_fx(&nes, "nes", "NES", "F5Nes", "NES-CART-F5000001", "NES-CART-F5000001", 0x56, false);
	bbp_path(old_sav, sizeof old_sav, BBP_BATTERY, &nes.old, 0, NULL);
	write_str(old_sav, "nes-live-v1");
	snprintf(old_bak, sizeof old_bak, "%s/nes-%s/00000001-save-1700000000.sav", BBP_BACKUPS_DIR, nes.old.key);
	write_str(old_bak, "nes-backup-v0");
	assert(bbp_route_game_folder(folder, sizeof folder, &nes.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
	bbp_game live_nes = {.system = "nes", .key = nes.old.key, .history_key = nes.owner_hex, .progress_dir = folder};
	assert(bbp_backup_key(live_key, sizeof live_key, &live_nes) > 0);
	n = history_list(live_key, false, list, 16);
	bool found_nes = false;
	for (int i = 0; i < n; i++)
		if (read_eq(list[i].path, "nes-backup-v0", 13)) found_nes = true;

	check_finding("F5", found_gba && found_nes,
		"released GBA and NES backups migrated atomically and visible to live Saves/Backups/<sys>-<64HEX>-1");
}

/* F6: (a) clean new-layout start + later 0.9.5 save reconciles; (b) real new-slot Toss journal recovered at startup. */
static void test_f6(void)
{
	game_fx g;
	init_fx(&g, "gba", "Game Boy Advance", "F6NewFirst", "gb3-F6NEWF1111111111111", "F6NF-11111111", 0x66, true);
	char folder[512], new_sav[560], old_sav[300], out[512];
	assert(bbp_route_game_folder(folder, sizeof folder, &g.spec, always_clear, NULL, true) == BBP_ROUTE_NEW);
	bbt_save_path(new_sav, sizeof new_sav, folder);
	write_str(new_sav, "new-first-save");
	bbp_path(old_sav, sizeof old_sav, BBP_BATTERY, &g.old, 0, NULL);
	write_str(old_sav, "later-095-save");
	rr_choice_ans = BBM_CHOICE_KEEP_CURRENT;
	bbm_set_legacy_choice_handler(rr_choice_cb, NULL);
	bbp_route_result r = bbp_route_game_folder(out, sizeof out, &g.spec, always_present, NULL, true);
	bbm_set_legacy_choice_handler(NULL, NULL);
	bool ok_new_first = (r == BBP_ROUTE_NEW && read_eq(new_sav, "new-first-save", 14));

	/* (b) Plant an exact prepared Toss journal inside Saves/<System>/<Game>/Slot 1/ (same binary format as postcard_files.c). */
	typedef struct {
		uint32_t magic, present, selected, bytes;
		char slot[256];
		char archive[sizeof(((hist_entry_t *)0)->path)];
	} toss_journal_disk;
	char slot_state[560], jdir[580], jstage[600], jprep[600];
	snprintf(slot_state, sizeof slot_state, "%s/Slot 1/Postcard 2.state", folder);
	snprintf(jdir, sizeof jdir, "%s.toss-journal", slot_state);
	snprintf(jstage, sizeof jstage, "%s/%u", jdir, (unsigned)SAFE_CURRENT);
	snprintf(jprep, sizeof jprep, "%s/prepared", jdir);
	write_str(jstage, "recoverable-postcard-bytes");
	toss_journal_disk tj = {
		.magic = 0x31544242u, .present = (1u << SAFE_CURRENT), .selected = SAFE_CURRENT, .bytes = 26u
	};
	snprintf(tj.slot, sizeof tj.slot, "Postcard 2.state");
	snprintf(tj.archive, sizeof tj.archive, "%s/gba-%s-1/00000001-delete-1700000000.state", BBP_PROGRESS_BACKUPS_DIR, g.owner_hex);
	write_bytes(jprep, &tj, sizeof tj);

	/* On FAT, Saves is also the 0.9.5 saves folder: its old system folders and files sit beside the new ones. The boot
	 * walk must not list them: it opens the four owned system folders once each and the games' Slot folders (three per
	 * game the earlier findings left), nothing else (the same on ext4 and on a case-insensitive card). */
	static const char *const old_dirs[] = { "gba", "gb", "nes", "psx", "Zelda (old notes)" };
	for (unsigned d = 0; d < sizeof old_dirs / sizeof *old_dirs; d++)
		for (unsigned i = 0; i < 12; i++) {
			char old_file[600];
			snprintf(old_file, sizeof old_file, "%s/%s/Game %u.sav", BB_PROGRESS_ROOT, old_dirs[d], i);
			write_str(old_file, "0.9.5");
		}
	counting_opens = true;
	dir_opens = system_opens = slot_opens = foreign_opens = 0;
	postcard_recover_toss_saves(BB_PROGRESS_ROOT);
	counting_opens = false;
	bool ok_toss = read_eq(slot_state, "recoverable-postcard-bytes", 26);
	bool opens_ok = foreign_opens == 0 && system_opens == 4 && slot_opens >= 3 && slot_opens % 3 == 0 &&
		dir_opens == system_opens + slot_opens;
	check_finding("F6-opens", opens_ok, "boot Toss recovery opens only the owned system folders and the games' Slot folders");
	if (!opens_ok) printf("  dir_opens=%u system=%u slot=%u foreign=%u\n", dir_opens, system_opens, slot_opens, foreign_opens);

	check_finding("F6", ok_new_first && ok_toss,
		"clean new-first folder reconciles later 0.9.5 save (no BLOCKED) and startup recovers new-slot Toss journal");
}

/* F7: backup-only, config .ini.bak, failed plan, phase-2 cancel, unified bbm_setup_run with families + owner dedup. */
static bool f7_plan_fail(unsigned i, char *t, size_t c, unsigned *p, unsigned *r, void *ctx)
{ (void)i; (void)t; (void)c; (void)p; (void)r; (void)ctx; return false; }
static bbm_one f7_move_ok(unsigned i, void *ctx) { (void)i; (void)ctx; return BBM_ONE_MOVED; }
static bool f7_plan_one(unsigned i, char *t, size_t c, unsigned *p, unsigned *r, void *ctx)
{ (void)i; (void)ctx; snprintf(t, c, "G"); *p = 2; *r = 0; return true; }
static bool f7_cancel_p2(void *ctx)
{ unsigned *n = ctx; return ++(*n) >= 3; }

typedef struct { unsigned plan_calls, move_calls; } dedup_spy;
static bool f7_setup_plan(const char *path, bb_move_plan *out, void *ctx)
{
	(void)path;
	dedup_spy *s = ctx;
	s->plan_calls++;
	out->files = 3;
	out->receipted = 0;
	return true;
}
static bbm_one f7_setup_move(const char *path, void *ctx)
{
	(void)path;
	dedup_spy *s = ctx;
	s->move_calls++;
	return BBM_ONE_MOVED;
}

static void test_f7(void)
{
	/* (a) Backup-only system AND .ini.bak recovery config detected by bbm_system_has_legacy. */
	write_str(BBP_BACKUPS_DIR "/nes-NES-CART-12345678/00000001-save-100.sav", "old-nes-bak");
	bool ok_bak_only = (bbm_system_has_legacy("nes", false) == BBP_LEGACY_PRESENT);
	write_str(BBP_CONFIG_DIR "/gb3-CFGONLY111111111111.ini.bak", "screen_size=2\n");
	bool ok_cfg_bak = (bbm_system_has_legacy("gba", true) == BBP_LEGACY_PRESENT);

	/* (b) Failed plan() must NOT report BBM_PHASE_DONE and must count plan_failed. */
	bbm_progress_store st;
	bbm_progress_init(&st);
	bbm_plan_batch b1 = {.count = 1, .plan = f7_plan_fail, .move = f7_move_ok};
	bbm_totals t1 = bbm_move_all_planned(&st, &b1);
	bbm_progress snap1 = {0};
	assert(bbm_progress_read(&st, &snap1));
	bool ok_plan_fail = (t1.plan_failed == 1 && snap1.phase == BBM_PHASE_FAILED);

	/* (c) Phase-2 cancel must publish BBM_PHASE_STOPPED (never BBM_PHASE_DONE). */
	unsigned calls = 0;
	bbm_progress_init(&st);
	bbm_plan_batch b2 = {.count = 2, .plan = f7_plan_one, .move = f7_move_ok, .cancel = f7_cancel_p2, .context = &calls};
	bbm_totals t2 = bbm_move_all_planned(&st, &b2);
	bbm_progress snap2 = {0};
	assert(bbm_progress_read(&st, &snap2));
	bool ok_p2_cancel = t2.stopped && (snap2.phase == BBM_PHASE_STOPPED);

	/* (d) Unified bbm_setup_run moves Drawings + Settings and deduplicates duplicate game owners. */
	write_str(BBP_DOODLES_DIR "/aabbccdd.bbd", "drawing-1");
	write_str(BBP_CONFIG_FILE, "theme=1\n");
	bbp_families_use(false, false);
	dedup_spy spy = {0};
	const bbm_setup_item items[2] = {
		{.title = "Dup Game", .path = "roms/copy1.gba", .owner_id = "OWNER-XYZ", .plan = f7_setup_plan, .move = f7_setup_move, .ctx = &spy},
		{.title = "Dup Game", .path = "roms/copy2.gba", .owner_id = "OWNER-XYZ", .plan = f7_setup_plan, .move = f7_setup_move, .ctx = &spy},
	};
	bbm_setup_batch sb = {.include_families = true, .items = items, .count = 2};
	bbm_progress_init(&st);
	bbm_totals ts = bbm_setup_run(&st, &sb);
	bbm_progress snaps = {0};
	assert(bbm_progress_read(&st, &snaps));
	bool ok_setup = !ts.stopped && ts.failed == 0 && ts.plan_failed == 0 &&
		snaps.phase == BBM_PHASE_DONE && spy.plan_calls == 1 && spy.move_calls == 1 &&
		!strcmp(bbp_drawings_dir(), BBP_DRAWINGS_NEW_DIR) &&
		!strcmp(bbp_settings_dir(), BBP_SETTINGS_NEW_DIR);

	check_finding("F7", ok_bak_only && ok_cfg_bak && ok_plan_fail && ok_p2_cancel && ok_setup,
		"backup-only + .ini.bak detected, failed plan & phase-2 cancel honest, bbm_setup_run moves families & dedups owners");
}

/* A4 NoLegacyAfterCommit: the first move commits, then its install fails (an I/O error): the
 * launch is held (never the writable old layout); the next launch installs the move and plays its bytes. */
static void test_a4(void)
{
	game_fx g;
	init_fx(&g, "gba", "Game Boy Advance", "Commit Then Fail", "gb3-A4CMIT1111111111111", "A4CM-11111111", 0xb4, true);
	char old[300], folder[512] = {0}, save[700];
	bbp_path(old, sizeof old, BBP_BATTERY, &g.old, 0, NULL);
	write_str(old, "a4-bytes");
	fail_install = true;
	bbp_route_result r1 = bbp_route_game_folder(folder, sizeof folder, &g.spec, always_present, NULL, true);
	bbp_session_end();
	fail_install = false;
	bbp_route_result r2 = bbp_route_game_folder(folder, sizeof folder, &g.spec, always_present, NULL, true);
	bbp_session_end();
	bbt_save_path(save, sizeof save, folder);
	check_finding("A4", r1 == BBP_ROUTE_BLOCKED && r2 == BBP_ROUTE_NEW && read_eq(save, "a4-bytes", 8),
		"NoLegacyAfterCommit: a failure after the first move's commit holds the launch, never the writable old layout");
}

/* E4 BatchPendingRuns: a game whose folder was published with no files and whose move is
 * committed but not installed (pending) is still work for the batch: its move runs. */
static bool e4_plan(const char *path, bb_move_plan *out, void *ctx)
{
	(void)path; (void)ctx;
	out->files = 0;
	out->receipted = 0;
	out->pending = 1;
	return true;
}
static void test_e4(void)
{
	dedup_spy spy = {0};
	const bbm_setup_item items[1] = {
		{.title = "Pending Game", .path = "roms/pending.gba", .owner_id = "OWNER-PEND", .plan = e4_plan, .move = f7_setup_move, .ctx = &spy},
	};
	bbm_setup_batch sb = {.include_families = false, .items = items, .count = 1};
	bbm_progress_store st;
	bbm_progress_init(&st);
	bbm_totals t = bbm_setup_run(&st, &sb);
	check_finding("E4", !t.stopped && t.failed == 0 && spy.move_calls == 1,
		"BatchPendingRuns: a clean folder with a committed, uninstalled move is still moved by the batch");
}

/* F9: combined battery + cheat edit on 0.9.5 updates Slot 1/Cheats on.ini, and .bad2/.rep + save_dir RTC work. */
static void test_f9_and_gaps(void)
{
	game_fx g;
	init_fx(&g, "gba", "Game Boy Advance", "F9Cheats", "gb3-F9CHET1111111111111", "F9CT-11111111", 0x99, true);
	char old_sav[300], old_cht[300], folder[512], slot1_on[560];
	bbp_path(old_sav, sizeof old_sav, BBP_BATTERY, &g.old, 0, NULL);
	bbp_path(old_cht, sizeof old_cht, BBP_CHEATS, &g.old, 0, NULL);
	write_str(old_sav, "bat-1");
	write_str(old_cht,
		"cheats = 2\n"
		"cheat0_desc = \"A\"\ncheat0_code = \"32000098 0002\"\ncheat0_enable = true\n"
		"cheat1_desc = \"B\"\ncheat1_code = \"3200009A 0004\"\ncheat1_enable = false\n");
	assert(bbp_route_game_folder(folder, sizeof folder, &g.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
	snprintf(slot1_on, sizeof slot1_on, "%s/Slot 1/Cheats on.ini", folder);

	/* Edit BOTH battery AND cheats in 0.9.5 at once -> USE_OLDER swaps whole gen + rebuilds Slot 1/Cheats on.ini! */
	write_str(old_sav, "bat-2");
	write_str(old_cht,
		"cheats = 2\n"
		"cheat0_desc = \"A\"\ncheat0_code = \"32000098 0002\"\ncheat0_enable = false\n"
		"cheat1_desc = \"B\"\ncheat1_code = \"3200009A 0004\"\ncheat1_enable = true\n");
	char out[512];
	rr_choice_ans = BBM_CHOICE_USE_OLDER;
	bbm_set_legacy_choice_handler(rr_choice_cb, NULL);
	assert(bbp_route_game_folder(out, sizeof out, &g.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
	bbm_set_legacy_choice_handler(NULL, NULL);

	uint64_t h = 14695981039346656037ull;
	for (const char *p = "3200009A0004"; *p; p++) h = (h ^ (unsigned char)*p) * 1099511628211ull;
	char want[128];
	snprintf(want, sizeof want, "# BreadBox slot cheat switches\nformat=1\non=%016llx\n", (unsigned long long)h);
	bool ok_cheats = read_eq(slot1_on, want, strlen(want));

	/* Parked .bad2 and .rep beside the legacy primary: the comparison is deferred, the current copy plays, nothing
	 * changes (the question waits for a readable old side). */
	char bad2[320], rep[320];
	snprintf(bad2, sizeof bad2, "%s.bad2", old_sav);
	snprintf(rep, sizeof rep, "%s.rep", old_sav);
	write_str(bad2, "parked-bad2");
	bool ok_bad2 = (bbp_route_game_folder(out, sizeof out, &g.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
	unlink(bad2);
	write_str(rep, "parked-rep");
	bool ok_rep = (bbp_route_game_folder(out, sizeof out, &g.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
	unlink(rep);

	/* Source gap: legacy BBP_RTC with non-default save_dir resolves inside save_dir. */
	bbp_game custom = {.system = "gb", .key = "GB3-CUSTOM01", .save_dir = "sdmc:/custom-saves"};
	char rtc_out[300];
	assert(bbp_path(rtc_out, sizeof rtc_out, BBP_RTC, &custom, 0, NULL) > 0);
	bool ok_rtc = !strcmp(rtc_out, "sdmc:/custom-saves/GB3-CUSTOM01.rtc");

	/* F9 part 2: GBA controls opened with verified progress_dir share one Controls.ini and ignore legacy games/gba/<key>-controls.ini. */
	char leg_ctl[300], new_ctl[560];
	bbp_path(leg_ctl, sizeof leg_ctl, BBP_PROFILE, &g.old, 0, "controls");
	write_str(leg_ctl, "a=2\n"); /* legacy says A->B */
	snprintf(new_ctl, sizeof new_ctl, "%s/Controls.ini", folder);
	write_str(new_ctl, "a=4\n"); /* collection wrote A->R in verified folder */
	bbp_game gba_live = {.system = "gba", .key = g.old.key, .progress_dir = folder};
	uint32_t keys_in[14] = {1,2,4,8,16,32,64,128,256,512,1024,2048,4096,8192};
	bb_controls ctl = {0};
	bb_controls_open_game(&ctl, &gba_live, BB_NEW, keys_in, true);
	bool ok_ctl = (ctl.profile.value[0] == 4);

	check_finding("F9", ok_cheats && ok_bad2 && ok_rep && ok_rtc && ok_ctl,
		"combined battery+cheat resync updates Slot 1/Cheats on.ini, GBA controls use verified Controls.ini, .bad2/.rep defer, save_dir RTC");
}

/* F10: monotonic publication without clobber + real pthread concurrent reader/writer stress test. */
typedef struct {
	bbm_progress_store *store;
	int stop;
	unsigned reads;
	unsigned tears;
} f10_thread_ctx;

static void *f10_reader_thread(void *arg)
{
	f10_thread_ctx *c = arg;
	bbm_progress snap = {0};
	while (!__atomic_load_n(&c->stop, __ATOMIC_ACQUIRE)) {
		if (bbm_progress_read(c->store, &snap)) {
			c->reads++;
			/* Every published snapshot binds files_done == n, files_total == n + 10, title == "G-<n>". */
			char expected[BBM_TITLE_CAP];
			snprintf(expected, sizeof expected, "G-%u", snap.files_done);
			if (snap.phase == BBM_PHASE_MOVING &&
			    (snap.files_total != snap.files_done + 10u || strcmp(snap.title, expected) != 0))
				c->tears++;
		}
	}
	return NULL;
}

/* F11: the cards through the route: the question on the launch thread (Back changes nothing and asks again; Use older
 * installs the older copy whole; never asked twice), an unreadable old side told once per run while the current copy
 * plays, and the hold card's restore of a whole backup. */
static int cards_asked, cards_notice[4], cards_picks;
static bbm_legacy_choice cards_answer;
static const char *edit_while_card_open;
static bbm_legacy_choice card_ask(const bbm_legacy_choice_info *info, void *ctx)
{
	(void)ctx;
	assert(info && info->folder);
	cards_asked++;
	if (edit_while_card_open && cards_asked == 1) write_str(edit_while_card_open, "snap-C");
	return cards_answer;
}
static void card_notice(bbm_notice what, void *ctx) { (void)ctx; cards_notice[what]++; }
static int card_pick(const bbm_whole_backup *list, int n, bbm_pick_reason hold, void *ctx)
{
	(void)list; (void)ctx;
	cards_picks += hold;
	return n > 0 ? 0 : -1;
}

/* F11b: a route off the menu thread (Setup's batch on the index worker, any worker) never draws a card. */
typedef struct { game_fx *g; char out[512]; bbp_route_result result; } off_menu_route;
static void *route_off_menu(void *arg)
{
	off_menu_route *r = arg;
	r->result = bbp_route_game_folder(r->out, sizeof r->out, &r->g->spec, always_present, NULL, true);
	return NULL;
}

static void test_f11(void)
{
	static const bbm_cards cards = {.ask = card_ask, .notice = card_notice, .pick_whole = card_pick};
	bbm_set_legacy_choice_handler(NULL, NULL);
	bbm_set_cards(&cards);
	cards_asked = cards_picks = 0;
	cards_notice[0] = cards_notice[1] = cards_notice[2] = cards_notice[3] = 0;
	game_fx g;
	init_fx(&g, "gba", "Game Boy Advance", "F11Cards", "gb3-F11CRD1111111111111", "F11C-11111111", 0x3b, true);
	char old_sav[300], folder[512], out[512], new_sav[560], bad2[320], journal[600];
	bbp_path(old_sav, sizeof old_sav, BBP_BATTERY, &g.old, 0, NULL);
	write_str(old_sav, "cards-first");
	assert(bbp_route_game_folder(folder, sizeof folder, &g.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
	bbt_save_path(new_sav, sizeof new_sav, folder);
	write_str(old_sav, "cards-older-095");
	/* Setup's batch never asks: the game is held for the player's own launch, where
	 * the question is asked on the menu thread. A route on any other thread gets no cards either. */
	g.spec.batch = true;
	bool ok_batch = bbp_route_game_folder(out, sizeof out, &g.spec, always_present, NULL, true) == BBP_ROUTE_BLOCKED &&
		cards_asked == 0 && cards_picks == 0 && read_eq(new_sav, "cards-first", 11);
	g.spec.batch = false;
	off_menu_route worker_route = {.g = &g};
	pthread_t worker;
	assert(!pthread_create(&worker, NULL, route_off_menu, &worker_route) && !pthread_join(worker, NULL));
	bool ok_thread = worker_route.result == BBP_ROUTE_BLOCKED && cards_asked == 0 && cards_picks == 0 &&
		read_eq(new_sav, "cards-first", 11);
	check_finding("F11b", ok_batch && ok_thread,
		"cards: Setup's batch and any route off the menu thread never ask; the game waits for the player's launch");
	cards_answer = BBM_CHOICE_HOLD;
	bool ok_back = bbp_route_game_folder(out, sizeof out, &g.spec, always_present, NULL, true) == BBP_ROUTE_BLOCKED &&
		cards_asked == 1 && read_eq(new_sav, "cards-first", 11);
	cards_answer = BBM_CHOICE_USE_OLDER;
	bool ok_older = bbp_route_game_folder(out, sizeof out, &g.spec, always_present, NULL, true) == BBP_ROUTE_NEW &&
		cards_asked == 2 && read_eq(new_sav, "cards-older-095", 15) &&
		bbp_route_game_folder(out, sizeof out, &g.spec, always_present, NULL, true) == BBP_ROUTE_NEW && cards_asked == 2;
	snprintf(bad2, sizeof bad2, "%s.tmp", old_sav);   /* a write in flight there: told once, current plays */
	write_str(bad2, "in flight");
	bool ok_unreadable = bbp_route_game_folder(out, sizeof out, &g.spec, always_present, NULL, true) == BBP_ROUTE_NEW &&
		bbp_route_game_folder(out, sizeof out, &g.spec, always_present, NULL, true) == BBP_ROUTE_NEW &&
		cards_notice[BBM_NOTICE_UNREADABLE] == 1 && cards_asked == 2;
	unlink(bad2);
	snprintf(journal, sizeof journal, "%s/.bb-tx/manifest", folder);
	write_str(journal, "an old development journal");
	bool ok_hold = bbp_route_game_folder(out, sizeof out, &g.spec, always_present, NULL, true) == BBP_ROUTE_NEW &&
		cards_picks == 1 && read_eq(new_sav, "cards-first", 11) && access(journal, F_OK) != 0 && cards_asked == 2;
	bbm_set_cards(NULL);
	check_finding("F11", ok_back && ok_older && ok_unreadable && ok_hold,
		"cards: Back asks again with nothing changed, Use older whole and asked once, unreadable told once, hold card restores");
}

/* F12-F14: launch recovery after interrupted receipt writes and deleted legacy saves. */
static void test_f12_14(void)
{
	static const bbm_cards cards = {.ask = card_ask, .notice = card_notice, .pick_whole = card_pick};
	bbm_set_legacy_choice_handler(NULL, NULL);
	bbm_set_cards(&cards);
	char old_sav[300], folder[512], out[512], new_sav[560], receipt[600];

	/* F12 KeepCutBetweenReceiptRenames: Keep commits (moved.id becomes its pre-image) and the power goes before the
	 * new receipt is installed: the next launch finishes it first, launches, and does not ask again. */
	game_fx g;
	init_fx(&g, "gba", "Game Boy Advance", "F12Keep", "gb3-F12KEP1111111111111", "F12K-11111111", 0x3c, true);
	bbp_path(old_sav, sizeof old_sav, BBP_BATTERY, &g.old, 0, NULL);
	write_str(old_sav, "keep-first");
	assert(bbp_route_game_folder(folder, sizeof folder, &g.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
	bbt_save_path(new_sav, sizeof new_sav, folder);
	snprintf(receipt, sizeof receipt, "%s/" BBM_RECEIPT, folder);
	write_str(old_sav, "keep-older-095");
	cards_asked = 0;
	cards_answer = BBM_CHOICE_KEEP_CURRENT;
	pid_t pid = fork();
	assert(pid >= 0);
	if (!pid) {
		cut_after_receipt_preimage = true;
		(void)bbp_route_game_folder(out, sizeof out, &g.spec, always_present, NULL, true);
		_exit(1);
	}
	int status;
	assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 42);
	bool primary_gone = access(receipt, F_OK) != 0;
	cards_asked = 0;
	bool ok_keep = primary_gone &&
		bbp_route_game_folder(out, sizeof out, &g.spec, always_present, NULL, true) == BBP_ROUTE_NEW &&
		cards_asked == 0 && access(receipt, F_OK) == 0 && read_eq(new_sav, "keep-first", 10) &&
		read_eq(old_sav, "keep-older-095", 14);
	check_finding("F12", ok_keep, "KeepCutBetweenReceiptRenames: a committed Keep finishes on the next launch, not asked again");

	/* F13 SnapshotChangedAtCard: the old side changes while the card is open: the answer is not applied to bytes the
	 * player never saw; the card comes again with the new summary. */
	game_fx g13;
	init_fx(&g13, "gba", "Game Boy Advance", "F13Snap", "gb3-F13SNP1111111111111", "F13S-11111111", 0x3d, true);
	bbp_path(old_sav, sizeof old_sav, BBP_BATTERY, &g13.old, 0, NULL);
	write_str(old_sav, "snap-A");
	assert(bbp_route_game_folder(folder, sizeof folder, &g13.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
	bbt_save_path(new_sav, sizeof new_sav, folder);
	write_str(old_sav, "snap-B");
	cards_asked = 0;
	cards_answer = BBM_CHOICE_USE_OLDER;
	edit_while_card_open = old_sav;                    /* C written while the first card is up */
	bbp_route_result r13 = bbp_route_game_folder(out, sizeof out, &g13.spec, always_present, NULL, true);
	edit_while_card_open = NULL;
	check_finding("F13", r13 == BBP_ROUTE_NEW && cards_asked == 2 && read_eq(new_sav, "snap-C", 6),
		"SnapshotChangedAtCard: an answer to B is not applied to C; C is asked, then installed");

	/* F14 EmptyOldSideNoQuestion (was EmptyOlderCopyRelaunches): a player who deletes the old files is not asked: an
	 * empty old side is no older copy; the current copy stays and the next launch finds it. */
	game_fx g14;
	init_fx(&g14, "gba", "Game Boy Advance", "F14Empty", "gb3-F14EMP1111111111111", "F14E-11111111", 0x3e, true);
	bbp_path(old_sav, sizeof old_sav, BBP_BATTERY, &g14.old, 0, NULL);
	write_str(old_sav, "empty-first");
	assert(bbp_route_game_folder(folder, sizeof folder, &g14.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
	assert(!unlink(old_sav));
	cards_asked = 0;
	cards_answer = BBM_CHOICE_USE_OLDER;
	char kept[600];
	bbt_save_path(kept, sizeof kept, folder);
	bool ok_empty = bbp_route_game_folder(out, sizeof out, &g14.spec, always_present, NULL, true) == BBP_ROUTE_NEW &&
		cards_asked == 0 && !strcmp(out, folder) && read_eq(kept, "empty-first", 11) &&
		bbp_route_game_folder(out, sizeof out, &g14.spec, always_present, NULL, true) == BBP_ROUTE_NEW &&
		!strcmp(out, folder) && cards_asked == 0;
	check_finding("F14", ok_empty, "EmptyOldSideNoQuestion: deleted old files ask nothing; the current copy stays");
	bbm_set_cards(NULL);
}

/* F15-F16: launch routing with a real card callback. */
static int count_tagged(const char *sys_dir, const char *tag)
{
	DIR *d = opendir(sys_dir);
	int n = 0;
	for (struct dirent *e; d && (e = readdir(d));) n += e->d_name[0] != '.' && strstr(e->d_name, tag) != NULL;
	if (d) closedir(d);
	return n;
}

static void test_f15_16(void)
{
	static const bbm_cards cards = {.ask = card_ask, .notice = card_notice, .pick_whole = card_pick};
	bbm_set_legacy_choice_handler(NULL, NULL);
	bbm_set_cards(&cards);
	char old_sav[300], folder[512], out[512], new_sav[560], away[600], sys_dir[300];
	snprintf(sys_dir, sizeof sys_dir, "%s/Game Boy Advance", BB_PROGRESS_ROOT);

	/* F15 HoldRestoreKeepsLiveName: the live folder is gone (outside the fault model) beside a whole backup, with and
	 * without a broken transaction, while loose progress is still there. The hold card puts the backup back under the
	 * original name and the launch plays it: the loose copy is never published as "(2)". */
	for (int broken = 0; broken < 2; broken++) {
		game_fx g;
		init_fx(&g, "gba", "Game Boy Advance", broken ? "F15Broken" : "F15Hold", broken ? "gb3-F15BRK1111111111111" :
			"gb3-F15HLD1111111111111", broken ? "F15B-11111111" : "F15H-11111111", 0x40 + broken, true);
		bbp_path(old_sav, sizeof old_sav, BBP_BATTERY, &g.old, 0, NULL);
		write_str(old_sav, "r1-first");
		assert(bbp_route_game_folder(folder, sizeof folder, &g.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
		bbt_save_path(new_sav, sizeof new_sav, folder);
		write_str(old_sav, "r2-older");
		cards_answer = BBM_CHOICE_USE_OLDER;            /* r1's generation goes to Earlier saves */
		assert(bbp_route_game_folder(out, sizeof out, &g.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
		bbp_session_end();
		write_str(old_sav, "r3-loose");
		bbm_whole_backup wb;                            /* the transaction owner is the whole backup's "O" line */
		assert(bbm_whole_backup_list(folder, &g.move, &wb, 1) == 1);
		snprintf(away, sizeof away, "sdmc:/away-F15-%d", broken);
		assert(!rename(folder, away));
		if (broken) {
			char man[700], line[128], owner[32] = "", next[700], junk[760];
			snprintf(man, sizeof man, "%s/.gen", wb.path);
			FILE *f = fopen(man, "r");
			while (f && fgets(line, sizeof line, f)) if (!strncmp(line, "O ", 2)) sscanf(line + 2, "%16s", owner);
			if (f) fclose(f);
			assert(strlen(owner) == 16);
			snprintf(next, sizeof next, "%s/.gen-%s-00000000000000f1-next", sys_dir, owner);
			snprintf(junk, sizeof junk, "%s/junk", next);
			write_str(junk, "not a manifest");
		}
		cards_picks = cards_asked = 0;
		cards_answer = BBM_CHOICE_KEEP_CURRENT;
		bbp_route_result r = bbp_route_game_folder(out, sizeof out, &g.spec, always_present, NULL, true);
		bbp_session_end();
		bool ok = r == BBP_ROUTE_NEW && !strcmp(out, folder) && cards_picks == 1 && read_eq(new_sav, "r1-first", 8) &&
			count_tagged(sys_dir, broken ? "F15B-11111111" : "F15H-11111111") == 1 &&
			bbp_route_game_folder(out, sizeof out, &g.spec, always_present, NULL, true) == BBP_ROUTE_NEW &&
			!strcmp(out, folder) && read_eq(old_sav, "r3-loose", 8);
		bbp_session_end();
		check_finding(broken ? "F15b" : "F15", ok, broken ?
			"HoldRestoreKeepsLiveName (broken next): the hold card restores under the original name, no (2) folder" :
			"HoldRestoreKeepsLiveName: no live folder beside a whole backup is a hold; restored under its name, no (2)");
	}

	/* F16 BatchRecoveryNoSecondFolder: a first move committed before a cut (no live folder yet), a batch whose listing
	 * was read before the recovery: the owner routed under a second title finds the recovered folder, never a new one. */
	game_fx g16;
	init_fx(&g16, "gba", "Game Boy Advance", "F16First", "gb3-F16BAT1111111111111", "F16B-11111111", 0x42, true);
	bbp_path(old_sav, sizeof old_sav, BBP_BATTERY, &g16.old, 0, NULL);
	write_str(old_sav, "batch-loose");
	pid_t pid = fork();
	assert(pid >= 0);
	if (!pid) {
		cut_after_commit = true;
		(void)bbp_route_game_folder(out, sizeof out, &g16.spec, always_present, NULL, true);
		_exit(1);
	}
	int status;
	assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 42);
	bool none_live = count_tagged(sys_dir, "F16B-11111111") == 0;
	bbm_batch_cache_begin();
	char seen[512];
	bool cached_absent = bbp_find_game_folder(seen, sizeof seen, g16.spec.system_folder, g16.spec.tag, g16.spec.verify,
		g16.spec.context) == BBP_FOLDER_ABSENT;
	bool first = bbp_route_game_folder(folder, sizeof folder, &g16.spec, always_present, NULL, true) == BBP_ROUTE_NEW;
	bbp_session_end();
	bbt_save_path(new_sav, sizeof new_sav, folder);
	write_str(new_sav, "played-after-recovery");
	bbp_folder_owner alias = g16.spec;
	alias.title = "F16 Alternate Title";
	bool second = bbp_route_game_folder(out, sizeof out, &alias, always_present, NULL, true) == BBP_ROUTE_NEW;
	bbp_session_end();
	bbm_batch_cache_end();
	check_finding("F16", none_live && cached_absent && first && second && !strcmp(out, folder) &&
		count_tagged(sys_dir, "F16B-11111111") == 1 && read_eq(new_sav, "played-after-recovery", 21),
		"BatchRecoveryNoSecondFolder: a recovered first move is found by the next route in the batch; one folder");

	/* F17 BatchKeepsSessionReservation: a batch move never releases a launch's reservation (its saves may still be
	 * draining): that game is skipped, the batch's own game moves and its reservation is given back. */
	game_fx gx, gy;
	init_fx(&gx, "gba", "Game Boy Advance", "F17Played", "gb3-F17PLY1111111111111", "F17P-11111111", 0x43, true);
	init_fx(&gy, "gba", "Game Boy Advance", "F17Other", "gb3-F17OTH1111111111111", "F17O-11111111", 0x44, true);
	char sav_x[300], sav_y[300], fx[512], fy[512];
	bbp_path(sav_x, sizeof sav_x, BBP_BATTERY, &gx.old, 0, NULL);
	bbp_path(sav_y, sizeof sav_y, BBP_BATTERY, &gy.old, 0, NULL);
	write_str(sav_x, "x-first");
	write_str(sav_y, "y-first");
	bool launched = bbp_route_game_folder(fx, sizeof fx, &gx.spec, always_present, NULL, true) == BBP_ROUTE_NEW;
	/* batch moves say so (no batch listing open here: the intent does not depend on it) */
	bbp_folder_owner bx = gx.spec, by = gy.spec;
	bx.batch = by.batch = true;
	bool skipped = bbp_route_game_folder(out, sizeof out, &bx, always_present, NULL, true) == BBP_ROUTE_BLOCKED;
	bool moved_y = bbp_route_game_folder(fy, sizeof fy, &by, always_present, NULL, true) == BBP_ROUTE_NEW;
	bool y_free = bbp_route_game_folder(out, sizeof out, &gy.spec, always_present, NULL, false) == BBP_ROUTE_NEW;
	bool x_still_held = bbp_route_game_folder(out, sizeof out, &gx.spec, always_present, NULL, false) == BBP_ROUTE_NEW;
	bbp_session_end();
	check_finding("F17", launched && skipped && moved_y && y_free && x_still_held,
		"BatchKeepsSessionReservation: a batch skips the launched game and gives back only its own reservations");

	/* F18 ParkedCopyStillCompares / ToldOncePerOwner: a parked .bad from a 0.9.5 repair beside a newer usable primary
	 * still reaches the question; five games with a write in flight are each told once, and the first is not told
	 * again on its next launch. */
	game_fx g18;
	init_fx(&g18, "gba", "Game Boy Advance", "F18Parked", "gb3-F18PRK1111111111111", "F18P-11111111", 0x45, true);
	char sav18[300], parked[320], f18[512], n18[600];
	bbp_path(sav18, sizeof sav18, BBP_BATTERY, &g18.old, 0, NULL);
	write_str(sav18, "p-first");
	assert(bbp_route_game_folder(f18, sizeof f18, &g18.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
	bbp_session_end();
	snprintf(parked, sizeof parked, "%s.bad", sav18);
	write_str(parked, "parked by a repair");
	write_str(sav18, "p-newer-095");
	bbt_save_path(n18, sizeof n18, f18);
	cards_asked = 0;
	cards_notice[BBM_NOTICE_UNREADABLE] = 0;
	cards_answer = BBM_CHOICE_USE_OLDER;
	bool compared = bbp_route_game_folder(out, sizeof out, &g18.spec, always_present, NULL, true) == BBP_ROUTE_NEW &&
		cards_asked == 1 && read_eq(n18, "p-newer-095", 11) && cards_notice[BBM_NOTICE_UNREADABLE] == 0 &&
		access(parked, F_OK) == 0;
	bbp_session_end();
	game_fx five[5];
	char tags[5][16], keys[5][32], titles[5][16];
	bool told = true;
	for (int k = 0; k < 5; k++) {
		snprintf(tags[k], sizeof tags[k], "F18%c-11111111", 'A' + k);
		snprintf(keys[k], sizeof keys[k], "gb3-F18TL%c111111111111", 'A' + k);
		snprintf(titles[k], sizeof titles[k], "F18Told%c", 'A' + k);
		init_fx(&five[k], "gba", "Game Boy Advance", titles[k], keys[k], tags[k], 0x50 + k, true);
		char sk[300], tmpk[320], fk[512];
		bbp_path(sk, sizeof sk, BBP_BATTERY, &five[k].old, 0, NULL);
		write_str(sk, "t-first");
		assert(bbp_route_game_folder(fk, sizeof fk, &five[k].spec, always_present, NULL, true) == BBP_ROUTE_NEW);
		bbp_session_end();
		snprintf(tmpk, sizeof tmpk, "%s.tmp", sk);
		write_str(tmpk, "in flight");
		told &= bbp_route_game_folder(out, sizeof out, &five[k].spec, always_present, NULL, true) == BBP_ROUTE_NEW;
		bbp_session_end();
	}
	told &= cards_notice[BBM_NOTICE_UNREADABLE] == 5;
	told &= bbp_route_game_folder(out, sizeof out, &five[0].spec, always_present, NULL, true) == BBP_ROUTE_NEW &&
		cards_notice[BBM_NOTICE_UNREADABLE] == 5;
	bbp_session_end();
	check_finding("F18", compared && told,
		"ParkedCopyStillCompares/ToldOncePerOwner: a parked .bad beside a newer primary is asked; five games told once each");

	/* F19 BackupOnlyBatterySealed: a released battery that exists only as its .bak moves with a seal naming it. */
	game_fx g19;
	init_fx(&g19, "gba", "Game Boy Advance", "F19BakOnly", "gb3-F19BAK1111111111111", "F19B-11111111", 0x46, true);
	char sav19[300], bak19[320], f19[512], seal19[600];
	bbp_path(sav19, sizeof sav19, BBP_BATTERY, &g19.old, 0, NULL);
	snprintf(bak19, sizeof bak19, "%s.bak", sav19);
	write_str(bak19, "only-the-backup");
	bool moved19 = bbp_route_game_folder(f19, sizeof f19, &g19.spec, always_present, NULL, true) == BBP_ROUTE_NEW;
	bbp_session_end();
	snprintf(seal19, sizeof seal19, "%s/Slot 1/" BBP_BATTERY_SEAL_NAME, f19);
	bbp_battery_seal seal;
	FILE *sf = fopen(seal19, "rb");
	bool read19 = sf && fread(&seal, sizeof seal, 1, sf) == 1;
	if (sf) fclose(sf);
	uint32_t want = (uint32_t)crc32(0, (const Bytef *)"only-the-backup", 15);
	bool names19 = read19 && !memcmp(seal.magic, BBP_BATTERY_SEAL_MAGIC, 8) && seal.next_size == 15 &&
		seal.next_crc == want && seal.crc == (uint32_t)crc32(0, (const Bytef *)&seal, offsetof(bbp_battery_seal, crc));
	check_finding("F19", moved19 && names19,
		"BackupOnlyBatterySealed: a battery moved from its .bak alone gets a valid seal naming exactly those bytes");

	/* F20 EarlierSavesFromOptions: after a normal Use older, the game's options entry lists the earlier generation and
	 * puts it back whole; while the game's session holds it, the entry refuses and changes nothing. */
	game_fx g20;
	init_fx(&g20, "gba", "Game Boy Advance", "F20Earlier", "gb3-F20EAR1111111111111", "F20E-11111111", 0x47, true);
	char sav20[300], f20[512], n20[600];
	bbp_path(sav20, sizeof sav20, BBP_BATTERY, &g20.old, 0, NULL);
	write_str(sav20, "e-first");
	assert(bbp_route_game_folder(f20, sizeof f20, &g20.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
	bbp_session_end();
	write_str(sav20, "e-older-095");
	cards_answer = BBM_CHOICE_USE_OLDER;
	bool switched = bbp_route_game_folder(out, sizeof out, &g20.spec, always_present, NULL, true) == BBP_ROUTE_NEW;
	bbt_save_path(n20, sizeof n20, f20);
	bool busy = bbp_earlier_saves(&g20.spec) == BBP_EARLIER_BUSY && read_eq(n20, "e-older-095", 11);   /* its session holds it */
	bbp_session_end();
	cards_picks = 0;
	bool put = bbp_earlier_saves(&g20.spec) == 1 && cards_picks == 0 && read_eq(n20, "e-first", 7);
	check_finding("F20", switched && busy && put,
		"EarlierSavesFromOptions: the options entry puts the switched-out copy back; refused while the session holds it");
	bbm_set_cards(NULL);
}

/* The owner id in a folder's .gen manifest (the "O" line). */
static void gen_owner(const char *folder, char owner[32])
{
	char man[700], line[128];
	owner[0] = 0;
	snprintf(man, sizeof man, "%s/.gen", folder);
	FILE *f = fopen(man, "r");
	while (f && fgets(line, sizeof line, f)) if (!strncmp(line, "O ", 2)) sscanf(line + 2, "%16s", owner);
	if (f) fclose(f);
}

/* F21 ForeignAtBuildPath: another game's folder sitting at this owner's transaction path is
 * never read or parked: the launch refuses, both folders stay exactly where they are. */
static void test_f21(void)
{
	game_fx a, b;
	init_fx(&a, "gba", "Game Boy Advance", "F21Owner", "gb3-F21OWN1111111111111", "F21A-11111111", 0x48, true);
	init_fx(&b, "gba", "Game Boy Advance", "F21Other", "gb3-F21OTH1111111111111", "F21B-11111111", 0x49, true);
	char sa[300], sb[300], fa[512], fb[512], out[512], owner[32], at[700], bat_a[600], bat_b[800];
	bbp_path(sa, sizeof sa, BBP_BATTERY, &a.old, 0, NULL);
	bbp_path(sb, sizeof sb, BBP_BATTERY, &b.old, 0, NULL);
	write_str(sa, "f21-a");
	write_str(sb, "f21-b");
	assert(bbp_route_game_folder(fa, sizeof fa, &a.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
	bbp_session_end();
	assert(bbp_route_game_folder(fb, sizeof fb, &b.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
	bbp_session_end();
	gen_owner(fa, owner);
	assert(strlen(owner) == 16);
	snprintf(at, sizeof at, "%s/Game Boy Advance/.gen-%s-00000000000000bb-build", BB_PROGRESS_ROOT, owner);
	assert(!rename(fb, at));
	bbp_route_result r = bbp_route_game_folder(out, sizeof out, &a.spec, always_present, NULL, true);
	bbp_session_end();
	bbt_save_path(bat_a, sizeof bat_a, fa);
	bbt_save_path(bat_b, sizeof bat_b, at);
	check_finding("F21", r == BBP_ROUTE_NEW && !strcmp(out, fa) && read_eq(bat_a, "f21-a", 5) && read_eq(bat_b, "f21-b", 5),
		"ForeignAtBuildPath: another game's folder at this owner's transaction path is never parked or read; the game plays");
	assert(!rename(at, fb));
}

/* F22 HoldRestorePreflight: a game with an earlier
 * copy whose pending transaction path holds another game's folder: that folder is not this game's (no hold, no card,
 * never counted among its transactions); the game plays from its own folder and the other folder is untouched. */
static void test_f22(void)
{
	static const bbm_cards cards = {.ask = card_ask, .notice = card_notice, .pick_whole = card_pick};
	bbm_set_cards(&cards);
	game_fx a, b;
	init_fx(&a, "gba", "Game Boy Advance", "F22Owner", "gb3-F22OWN1111111111111", "F22A-11111111", 0x4a, true);
	init_fx(&b, "gba", "Game Boy Advance", "F22Other", "gb3-F22OTH1111111111111", "F22B-11111111", 0x4b, true);
	char sa[300], sb[300], fa[512], fb[512], out[512], owner[32], at[700], bat_a[600], bat_b[800];
	bbp_path(sa, sizeof sa, BBP_BATTERY, &a.old, 0, NULL);
	bbp_path(sb, sizeof sb, BBP_BATTERY, &b.old, 0, NULL);
	write_str(sa, "f22-a-first");
	write_str(sb, "f22-b");
	assert(bbp_route_game_folder(fa, sizeof fa, &a.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
	bbp_session_end();
	write_str(sa, "f22-a-older");
	cards_answer = BBM_CHOICE_USE_OLDER;                       /* the first generation goes to Earlier saves */
	assert(bbp_route_game_folder(out, sizeof out, &a.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
	bbp_session_end();
	assert(bbp_route_game_folder(fb, sizeof fb, &b.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
	bbp_session_end();
	gen_owner(fa, owner);
	assert(strlen(owner) == 16);
	snprintf(at, sizeof at, "%s/Game Boy Advance/.gen-%s-00000000000000cc-next", BB_PROGRESS_ROOT, owner);
	assert(!rename(fb, at));
	cards_picks = 0;
	cards_answer = BBM_CHOICE_KEEP_CURRENT;
	bbp_route_result r = bbp_route_game_folder(out, sizeof out, &a.spec, always_present, NULL, true);
	bbp_session_end();
	bbt_save_path(bat_a, sizeof bat_a, fa);
	bbt_save_path(bat_b, sizeof bat_b, at);
	check_finding("F22", r == BBP_ROUTE_NEW && !strcmp(out, fa) && cards_picks == 0 && read_eq(bat_a, "f22-a-older", 11) &&
		read_eq(bat_b, "f22-b", 5),
		"HoldRestorePreflight: another game's folder at the transaction name is not held; the game plays, nothing moved");
	assert(!rename(at, fb));
	bbm_set_cards(NULL);
}

static void test_f10(void)
{
	bbm_progress_store st;
	bbm_progress_init(&st);
	__atomic_store_n(&st.seq, 10u, __ATOMIC_RELEASE);
	bbm_plan_batch empty = {.count = 0};
	(void)bbm_move_all_planned(&st, &empty);
	bool ok_no_clobber = (__atomic_load_n(&st.seq, __ATOMIC_ACQUIRE) >= 10u);

	bbm_progress_init(&st);
	f10_thread_ctx tctx = {.store = &st};
	pthread_t tid;
	assert(!pthread_create(&tid, NULL, f10_reader_thread, &tctx));
	for (unsigned i = 1; i <= 20000; i++) {
		bbm_progress p = {.phase = BBM_PHASE_MOVING, .files_done = i, .files_total = i + 10u};
		snprintf(p.title, sizeof p.title, "G-%u", i);
		snprintf(p.kind, sizeof p.kind, "battery save");
		bbm_progress_write(&st, &p);
	}
	__atomic_store_n(&tctx.stop, 1, __ATOMIC_RELEASE);
	assert(!pthread_join(tid, NULL));
	bool ok_concurrent = (tctx.reads > 0 && tctx.tears == 0);

	check_finding("F10", ok_no_clobber && ok_concurrent,
		"monotonic publication without clobber + 20k concurrent pthread reader/writer snapshots with 0 tears");
}

/* S7 ExtrasNeverStrand: a player drops an extra .sav into Slot 1, an extra folder into it and a file
 * at the game folder's root. Use older, Earlier saves and Keep each go through; the extras are never deleted or
 * adopted: they leave with the outgoing generation into its whole backup, untouched. */
static bool tree_has(const char *dir, const char *rel_leaf, const char *want, size_t n, int depth)
{
	DIR *d = opendir(dir);
	bool hit = false;
	for (struct dirent *e; d && !hit && (e = readdir(d));) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
		char p[1200];
		snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
		if (!strcmp(e->d_name, rel_leaf) && (!want || read_eq(p, want, n))) hit = true;
		else if (depth < 6 && e->d_type == DT_DIR) hit = tree_has(p, rel_leaf, want, n, depth + 1);
	}
	if (d) closedir(d);
	return hit;
}
static void test_s7(void)
{
	static const bbm_cards cards = {.ask = card_ask, .notice = card_notice, .pick_whole = card_pick};
	bbm_set_cards(&cards);
	game_fx g;
	init_fx(&g, "gba", "Game Boy Advance", "Extras Game", "gb3-S7EXTR1111111111111", "S7EX-11111111", 0xa7, true);
	char old[300], folder[512], save[700], extra[700], extra_dir[700], root_file[700], backups[700];
	bbp_path(old, sizeof old, BBP_BATTERY, &g.old, 0, NULL);
	write_str(old, "s7-first");
	assert(bbp_route_game_folder(folder, sizeof folder, &g.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
	bbp_session_end();
	snprintf(extra, sizeof extra, "%s/Slot 1/Dropped.sav", folder);
	snprintf(extra_dir, sizeof extra_dir, "%s/Slot 1/My notes", folder);
	snprintf(root_file, sizeof root_file, "%s/readme.txt", folder);
	write_str(extra, "hand-made-sav");
	assert(!test_mkdir(extra_dir, 0700));
	write_str(root_file, "players-notes");
	snprintf(backups, sizeof backups, "%s", BBP_PROGRESS_BACKUPS_DIR);
	/* Use older */
	write_str(old, "s7-older");
	cards_answer = BBM_CHOICE_USE_OLDER;
	bool older = bbp_route_game_folder(folder, sizeof folder, &g.spec, always_present, NULL, true) == BBP_ROUTE_NEW;
	bbp_session_end();
	bbt_save_path(save, sizeof save, folder);
	older = older && read_eq(save, "s7-older", 8) && tree_has(backups, "Dropped.sav", "hand-made-sav", 13, 0) &&
		tree_has(backups, "readme.txt", "players-notes", 13, 0) && tree_has(backups, "My notes", NULL, 0, 0);
	/* the extras again in the live folder, then Earlier saves */
	write_str(extra, "hand-made-2");
	write_str(root_file, "notes-2");
	cards_picks = 0;
	int put_back = bbp_earlier_saves(&g.spec);
	bool earlier = put_back == 1 && bbp_route_game_folder(folder, sizeof folder, &g.spec, always_present, NULL, true) == BBP_ROUTE_NEW;
	bbp_session_end();
	earlier = earlier && tree_has(backups, "Dropped.sav", "hand-made-2", 11, 0) && tree_has(backups, "readme.txt", "notes-2", 7, 0);
	/* Keep current with extras in place */
	write_str(extra, "hand-made-3");
	write_str(old, "s7-newest-old");
	cards_answer = BBM_CHOICE_KEEP_CURRENT;
	bool keep = bbp_route_game_folder(folder, sizeof folder, &g.spec, always_present, NULL, true) == BBP_ROUTE_NEW;
	bbp_session_end();
	keep = keep && read_eq(extra, "hand-made-3", 11) &&
		bbp_route_game_folder(folder, sizeof folder, &g.spec, always_present, NULL, true) == BBP_ROUTE_NEW;
	bbp_session_end();
	check_finding("S7", older && earlier && keep,
		"ExtrasNeverStrand: an extra .sav, folder or root file never strands Use older, Earlier saves or Keep; extras are carried, never lost");
	bbm_set_cards(NULL);
}

/* E1 EarlierSavesAfterQuit: a launch keeps the game's reservation for its session;
 * when the session's saves are written (bb_save's end job calls bbp_session_saves_done) Earlier saves works without
 * another launch. */
static void test_e1(void)
{
	static const bbm_cards cards = {.ask = card_ask, .notice = card_notice, .pick_whole = card_pick};
	bbm_set_cards(&cards);
	game_fx g;
	init_fx(&g, "gba", "Game Boy Advance", "Quit Game", "gb3-E1QUIT1111111111111", "E1QT-11111111", 0xe1, true);
	char old[300], folder[512];
	bbp_path(old, sizeof old, BBP_BATTERY, &g.old, 0, NULL);
	write_str(old, "e1");
	assert(bbp_route_game_folder(folder, sizeof folder, &g.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
	bool busy = bbp_earlier_saves(&g.spec) == BBP_EARLIER_BUSY;   /* the session holds it */
	bbp_session_saves_done();                                 /* the end job: saves written */
	bool open_now = bbp_earlier_saves(&g.spec) >= 0;
	check_finding("E1", busy && open_now, "EarlierSavesAfterQuit: the session's reservation ends when its saves are written");
	bbm_set_cards(NULL);
}

/* F cards: (3) Back on the two-copies card is a declined launch (quiet return, no
 * SD error); (2) an Earlier-saves list that cannot be read is the SD error, never an empty list; (5) a damaged receipt
 * offers the hold card on launch. */
static unsigned f_picks, empty_options;
static int f_pick(const bbm_whole_backup *list, int n, bbm_pick_reason why, void *ctx)
{
	(void)list; (void)ctx;
	f_picks++;
	if (!n && why == BBM_PICK_OPTIONS) empty_options++;
	cards_picks += why != BBM_PICK_OPTIONS;
	return n > 0 ? 0 : -1;
}
static void test_f_cards(void)
{
	static const bbm_cards cards = {.ask = card_ask, .notice = card_notice, .pick_whole = f_pick};
	bbm_set_cards(&cards);
	game_fx g;
	/* Earlier saves reaches the same empty picker with or without a flat button mapping. */
	for (int gba = 0; gba < 2; gba++) {
		init_fx(&g, gba ? "gba" : "ps1", gba ? "Game Boy Advance" : "PlayStation", "Mapped",
			gba ? "gb3-MAPPED1111111111111" : "Mapped", gba ? "MAPG-11111111" : "MAPP-11111111", 0xda + gba, gba);
		char profile[512];
		bbp_path(profile, sizeof profile, BBP_PROFILE, &g.old, 0, "controls");
		empty_options = 0;
		assert(bbp_earlier_saves(&g.spec) == 0 && empty_options == 1);
		write_str(profile, "a=2\n");
		assert(bbp_legacy_progress(&g.old, 1) == BBP_LEGACY_PRESENT);
		assert(bbp_earlier_saves(&g.spec) == 0 && empty_options == 2 && read_eq(profile, "a=2\n", 4));
	}
	init_fx(&g, "gba", "Game Boy Advance", "Card Game", "gb3-FCARD11111111111111", "FCRD-11111111", 0xfc, true);
	char old[300], folder[512], receipt[600], backups[700];
	bbp_path(old, sizeof old, BBP_BATTERY, &g.old, 0, NULL);
	write_str(old, "fc-first");
	assert(bbp_earlier_saves(&g.spec) == BBP_EARLIER_BUSY);   /* a real flat save is waiting */
	assert(bbp_route_game_folder(folder, sizeof folder, &g.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
	bbp_session_end();
	/* (3) */
	write_str(old, "fc-changed");
	cards_answer = BBM_CHOICE_HOLD;
	bool back = bbp_route_game_folder(folder, sizeof folder, &g.spec, always_present, NULL, true) == BBP_ROUTE_BLOCKED &&
		bbp_route_declined();
	bbp_session_end();
	cards_answer = BBM_CHOICE_KEEP_CURRENT;
	assert(bbp_route_game_folder(folder, sizeof folder, &g.spec, always_present, NULL, true) == BBP_ROUTE_NEW);
	bbp_session_end();
	bool fresh = bbp_route_game_folder(folder, sizeof folder, &g.spec, always_present, NULL, true) == BBP_ROUTE_NEW &&
		!bbp_route_declined();
	bbp_session_end();
	/* (2) the backup group's Whole folder cannot be read */
	bbm_backup_group_for(&g.move, folder, backups, sizeof backups);
	char whole[800];
	snprintf(whole, sizeof whole, "%s/Whole", backups);
	mkparents(whole);
	(void)mkdir(whole, 0700);
	assert(!chmod(whole, 0));
	f_picks = 0;
	bool unreadable = bbp_earlier_saves(&g.spec) == -1 && f_picks == 0;
	assert(!chmod(whole, 0700));
	/* (5) */
	snprintf(receipt, sizeof receipt, "%s/" BBM_RECEIPT, folder);
	write_str(receipt, "damaged receipt");
	cards_picks = 0;
	bool hold = bbp_route_game_folder(folder, sizeof folder, &g.spec, always_present, NULL, true) != BBP_ROUTE_LEGACY &&
		cards_picks == 1;
	bbp_session_end();
	check_finding("F", back && fresh && unreadable && hold,
		"Cards: Back is a quiet decline; an unreadable Earlier-saves list is the SD error; a damaged receipt offers the hold card");
	bbm_set_cards(NULL);
}

/* D1 ForeignAtChosenName: a name that was free when the publication looked (here: the batch's cached
 * listing) and holds another game's folder by the time it commits is taken: the next numbered name is used, and the
 * other folder is untouched. */
static void test_d1(void)
{
	game_fx a, b;
	init_fx(&a, "gba", "Game Boy Advance", "Same Title", "gb3-D1AAAA1111111111111", "D1SAME-11111111", 0x71, true);
	init_fx(&b, "gba", "Game Boy Advance", "Same Title", "gb3-D1BBBB1111111111111", "D1SAME-11111111", 0x72, true);
	char fa[512] = {0}, fb[512] = {0}, gid[600], probe[600];
	bbm_batch_cache_begin();
	snprintf(probe, sizeof probe, "%s/Game Boy Advance", BB_PROGRESS_ROOT);
	(void)bbm_cache_lookup(probe, "Same Title [D1SAME-11111111]", NULL, NULL);   /* listed now: the name is free */
	pid_t pid = fork();
	assert(pid >= 0);
	if (!pid) {
		bbm_batch_cache_end();
		_exit(bbp_route_game_folder(fb, sizeof fb, &b.spec, always_present, NULL, true) == BBP_ROUTE_NEW ? 0 : 1);
	}
	int status = 0;
	assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0);
	snprintf(fb, sizeof fb, "%s/Game Boy Advance/Same Title [D1SAME-11111111]", BB_PROGRESS_ROOT);
	snprintf(gid, sizeof gid, "%s/game.id", fb);
	bbp_route_result r = bbp_route_game_folder(fa, sizeof fa, &a.spec, always_present, NULL, true);
	bbp_session_end();
	bbm_batch_cache_end();
	check_finding("D1", r == BBP_ROUTE_NEW && strcmp(fa, fb) && strstr(fa, "(2) Same Title") && read_eq(gid, b.rec, sizeof b.rec),
		"ForeignAtChosenName: another game's folder at the chosen name is taken: the next numbered name, the other untouched");
}

/* Save naming: the in-game save is named after the game, recorded at the first publication. */
static void test_names(void)
{
	static const bbm_cards cards = {.ask = card_ask, .notice = card_notice, .pick_whole = card_pick};
	bbm_set_cards(&cards);
	game_fx a, b, c;
	char old[300], folder[512], want[700], legacy[700], path[700], extra[700];
	(void)legacy;
	/* N1 SaveNamedAfterGame */
	init_fx(&a, "gba", "Game Boy Advance", "Wario Land 3", "gb3-NAMEAA1111111111111", "NAMA-11111111", 0x61, true);
	bbp_path(old, sizeof old, BBP_BATTERY, &a.old, 0, NULL);
	write_str(old, "n1-bytes");
	bbp_route_result r = bbp_route_game_folder(folder, sizeof folder, &a.spec, always_present, NULL, true);
	bbp_session_end();
	snprintf(want, sizeof want, "%s/Slot 1/Wario Land 3.sav", folder);
	snprintf(legacy, sizeof legacy, "%s/Slot 1/Battery.sav", folder);
	bbt_save_path(path, sizeof path, folder);
	check_finding("N1", r == BBP_ROUTE_NEW && read_eq(want, "n1-bytes", 8) && access(legacy, F_OK) && !strcmp(path, want),
		"SaveNamedAfterGame: the first move names the save after the game and records it");
	/* N3 OtherSaveTold: a second .sav in the slot is left alone and told once per run */
	snprintf(extra, sizeof extra, "%s/Slot 1/Dropped In.sav", folder);
	write_str(extra, "hand-made");
	cards_notice[BBM_NOTICE_OTHER_SAVE] = 0;
	bool told = bbp_route_game_folder(folder, sizeof folder, &a.spec, always_present, NULL, true) == BBP_ROUTE_NEW;
	bbp_session_end();
	told = told && bbp_route_game_folder(folder, sizeof folder, &a.spec, always_present, NULL, true) == BBP_ROUTE_NEW;
	bbp_session_end();
	check_finding("N3", told && cards_notice[BBM_NOTICE_OTHER_SAVE] == 1 && read_eq(extra, "hand-made", 9) &&
		read_eq(want, "n1-bytes", 8), "OtherSaveTold: another .sav in the slot is not used, left as it is, told once");
	/* N2 EmptyTitleRecordsSave: a title that cleans to nothing records the name "Save": the save is
	 * "Save.sav", never a guessed fallback name, and it stays so after Use older */
	init_fx(&b, "gba", "Game Boy Advance", "???", "gb3-NAMEBB1111111111111", "NAMB-11111111", 0x62, true);
	bbp_path(old, sizeof old, BBP_BATTERY, &b.old, 0, NULL);
	write_str(old, "n2-first");
	r = bbp_route_game_folder(folder, sizeof folder, &b.spec, always_present, NULL, true);
	bbp_session_end();
	snprintf(want, sizeof want, "%s/Slot 1/Save.sav", folder);
	bool first = r == BBP_ROUTE_NEW && read_eq(want, "n2-first", 8);
	write_str(old, "n2-older");
	cards_answer = BBM_CHOICE_USE_OLDER;
	r = bbp_route_game_folder(folder, sizeof folder, &b.spec, always_present, NULL, true);
	bbp_session_end();
	check_finding("N2", first && r == BBP_ROUTE_NEW && read_eq(want, "n2-older", 8),
		"EmptyTitleRecordsSave: a title that cleans to nothing records the save name \"Save\"");
	/* N4 LongestTitle: the longest title's save, with its .bak / .tmp siblings, fits the save and safe-file buffers */
	char longest[200];
	memset(longest, 'W', 150);
	longest[150] = 0;
	init_fx(&c, "gba", "Game Boy Advance", longest, "gb3-NAMECC1111111111111", "NAMC-11111111", 0x63, true);
	bbp_path(old, sizeof old, BBP_BATTERY, &c.old, 0, NULL);
	write_str(old, "n4");
	r = bbp_route_game_folder(folder, sizeof folder, &c.spec, always_present, NULL, true);
	bbp_session_end();
	int n = bbt_save_path(path, sizeof path, folder);
	check_finding("N4", r == BBP_ROUTE_NEW && read_eq(path, "n4", 2) && n > 0 && n + 8 < 512 && n + 8 < SAFE_PATH_CAP,
		"LongestTitle: the longest title's save path and its .bak/.tmp fit every save buffer");
	bbm_set_cards(NULL);
}

int main(void)
{
	__real_mkdir("sdmc:", 0700); mkdir("sdmc:/3ds", 0700); mkdir(BBP_ROOT, 0700);
	test_f1();
	test_f2();
	test_f3();
	test_f5();
	test_f6();
	test_f7();
	test_f9_and_gaps();
	test_f12_14();
	test_f15_16();
	test_f21();
	test_f22();
	test_names();
	test_d1();
	test_e4();
	test_e1();
	test_f_cards();
	test_a4();
	test_s7();
	test_f11();
	test_f10();
	printf("move_regressions: %u failing case(s)\n", failures);
	return failures ? 1 : 0;
}
