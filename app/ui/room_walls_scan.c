/* After-game corkboard scan worker (BB_JOB_ROOM_BOARD), split verbatim out of
 * room_walls.c so room_walls.c can live in romfs:/modules/home.bbh with zero
 * bb_later worker callbacks inside the Home image. Kept in BreadBox.elf.
 * GPL-2.0-or-later. */
#include <3ds.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "app_config.h"
#include "app_log.h"
#include "app_paths.h"
#include "bb_after_game.h"
#include "bb_registry.h"
#include "bb_save.h"
#include "bb_slots.h"
#include "cold_code.h"
#include "room_walls.h"
#include "room_workers.h"
#include "safefile.h"
#include "ui_format.h"

BB_MENU_OBJECT_TEXT_CONST;

#define BOARD_FILE bbp_board_file()

static volatile unsigned board_gen = 1;   // bumped by the job after it wrote the board's file
static void *deferred_scan BB_LATE_BSS;

unsigned bb_room_walls_board_gen(void)
{
	return __atomic_load_n(&board_gen, __ATOMIC_ACQUIRE);
}

bool bb_room_walls_scan_pending(void)
{
	return __atomic_load_n(&deferred_scan, __ATOMIC_ACQUIRE) != NULL;
}

// ---------------------------------------------------------------- after a game (the later thread)

typedef struct {
#if BB_PS1_FOLDERS
	const bb_legacy_continue_ops *moved;   // PS1: its moved folder replaces base (looked up on the later thread)
#endif
	bool ps1;                        // savestates.c's names (<prefix>.stN.thm, .sta.thm), else the save service's
	char base[512];                  // <base>.stateN.thm (bb_slots.h: Continue is .state10)
	char game[ROOM_BOARD_PATH_LEN], title[ROOM_BOARD_TITLE_LEN];
	uint32_t ended;
	unsigned launch_epoch;           // bb_launch_requests() when queued; a newer launch stops the scan early
} scan_job;

static BB_MENU_CODE bool board_stopped(const scan_job *j)
{
	return bb_launch_requests() != j->launch_epoch;
}

#define PIC_MAX (256 * 240)

// a state's picture: its time, and its pixels into px (w x h rows) when want. slot: the board's card
// index (0..11, shown as slot + 1), BB_SLOTS for Continue; the files behind them are bb_slots.h's
static bool thm_read(const scan_job *j, int slot, uint32_t *saved, uint16_t *px, int *w, int *h, bool want)
{
	char path[600];
#if BB_PS1_FOLDERS
	if (j->ps1 && bbp_new_state_base(j->base)) {   // a moved game's Slot 1: the folder names of every system
		unsigned file = slot == BB_SLOTS ? BB_SLOT_CONTINUE : (unsigned)bb_slot_file(slot);
		int length = bbp_shared_state_path(path, sizeof path, j->base, file, ".thm");
		if (length < 0 || length >= (int)sizeof path) return false;
	} else
#endif
	if (j->ps1) {
		if (slot == BB_SLOTS) snprintf(path, sizeof(path), "%s" BBP_LOOSE_AUTO_EXT ".thm", j->base);
		else snprintf(path, sizeof(path), "%s" BBP_LOOSE_STATE_EXT_FMT ".thm", j->base, bb_ps1_slot_file(slot));
#if BB_PROGRESS_PATHS
	} else {
		unsigned file = slot == BB_SLOTS ? BB_SLOT_CONTINUE : (unsigned)bb_slot_file(slot);
		int length = bbp_shared_state_path(path, sizeof path, j->base, file, ".thm");
		if (length < 0 || length >= (int)sizeof path) return false;
	}
#else
	} else snprintf(path, sizeof(path), "%s" BBP_STATE_FILE_STEM "%d.thm", j->base, slot == BB_SLOTS ? BB_SLOT_CONTINUE : bb_slot_file(slot));
#endif
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	bool ok;
	if (j->ps1) {   // savestates.c: u32 "P3TH", u16 w, h, u32 saved
		uint8_t hd[12];
		ok = fread(hd, 1, 12, f) == 12 && !memcmp(hd, "P3TH", 4);
		*w = hd[4] | hd[5] << 8;
		*h = hd[6] | hd[7] << 8;
		*saved = hd[8] | hd[9] << 8 | hd[10] << 16 | (uint32_t)hd[11] << 24;
	} else {        // bb_save.c: "BBTHUMB1", u32 crc, saved, played, u16 w, h
		uint8_t hd[24];
		ok = fread(hd, 1, 24, f) == 24 && !memcmp(hd, "BBTHUMB1", 8);
		*saved = hd[12] | hd[13] << 8 | hd[14] << 16 | (uint32_t)hd[15] << 24;
		*w = hd[20] | hd[21] << 8;
		*h = hd[22] | hd[23] << 8;
	}
	ok = ok && *w > 0 && *h > 0 && *w * *h <= PIC_MAX && *saved;
	if (ok && want) ok = fread(px, 2, (size_t)(*w * *h), f) == (size_t)(*w * *h);
	fclose(f);
	return ok;
}

static void scan(void *arg)
{
	scan_job *j = arg;
	if (board_stopped(j)) {
		free(__atomic_exchange_n(&deferred_scan, j, __ATOMIC_ACQ_REL));
		return;
	}
	u64 t0 = svcGetSystemTick();
	bool stopped = false;
	room_board *b = malloc(sizeof(room_board));
	room_card *c = malloc(sizeof(room_card));
	if (!b || !c) goto out;
	b->n = 0;
	safe_recover(BOARD_FILE);
	long bytes;
	safe_name_t at = safe_name(BOARD_FILE, &bytes);
	if (at == SAFE_NAME_PRESENT) {
		uint8_t *data = bytes > 0 ? malloc((size_t)bytes) : NULL;
		bool read_ok = data && safe_read_exact(BOARD_FILE, data, bytes) == SAFE_NAME_PRESENT &&
			room_board_read(b, data, bytes);
		// The decoder skips individual damaged cards. Keep the others and allow new tickets.
		if (read_ok && room_board_size(b) != (size_t)bytes) log_printf("room: skipped damaged board data\n");
		free(data);
		if (!read_ok) goto unreadable;
	} else {
		unsigned present;
		if (at != SAFE_NAME_ABSENT || safe_candidates(BOARD_FILE, &present) != SAFE_NAME_ABSENT) goto unreadable;
	}
	if (board_stopped(j)) { stopped = true; goto out; }
	int added = 0;
	memset(c, 0, offsetof(room_card, cell));
	c->kind = ROOM_CARD_PLAYED;
	c->time = j->ended;
	snprintf(c->game, sizeof(c->game), "%s", j->game);
	ui_copy_text(c->title, sizeof(c->title), j->title);
	added += room_board_put(b, c);
#if BB_PS1_FOLDERS
	char moved[sizeof j->base];
	if (j->moved && j->moved->state_base && j->moved->state_base(moved, sizeof moved))
		snprintf(j->base, sizeof j->base, "%s", moved);
#endif
	if (j->base[0]) {
		uint16_t *px = malloc(PIC_MAX * 2);
		for (int slot = 0; slot <= BB_SLOTS && px; slot++) {
			if (board_stopped(j)) { stopped = true; break; }
			int kind = slot == BB_SLOTS ? ROOM_CARD_CONTINUE : ROOM_CARD_STATE, w, h;
			uint32_t saved;
			if (!thm_read(j, slot, &saved, px, &w, &h, false) || saved <= room_board_time(b, kind, slot, j->game)) continue;
			if (board_stopped(j)) { stopped = true; break; }
			if (!thm_read(j, slot, &saved, px, &w, &h, true)) continue;
			memset(c, 0, offsetof(room_card, cell));
			c->kind = (uint8_t)kind;
			c->slot = (uint8_t)(slot == BB_SLOTS ? 0 : slot);
			c->has_cell = true;
			c->time = saved;
			snprintf(c->game, sizeof(c->game), "%s", j->game);
			ui_copy_text(c->title, sizeof(c->title), j->title);
			room_picture pic = { px, w, h, w, false };
			room_board_postcard(c->cell, &pic, c->title, kind, c->slot, saved);
			added += room_board_put(b, c);
		}
		free(px);
	}
	if (stopped || board_stopped(j)) { stopped = true; goto out; }
	if (bbp_family_blocked(false)) goto out;
	size_t n = room_board_size(b);
	uint8_t *d = malloc(n);
	FILE *o = d ? safe_begin(BOARD_FILE) : NULL;
	bool ok = o && room_board_write(b, d, n) == n && fwrite(d, 1, n, o) == n;
	if (o) ok = safe_finish(o, BOARD_FILE, ok);
	free(d);
	if (ok) __atomic_add_fetch(&board_gen, 1, __ATOMIC_RELEASE);
	log_printf("room: board +%d cards, %d in all, %s (%u ms)\n", added, b->n, ok ? "written" : "NOT written",
		(unsigned)((svcGetSystemTick() - t0) / (SYSCLOCK_ARM11 / 1000)));
	goto out;
unreadable:
	log_printf("room: board read failed\n");
out:
	free(c);
	free(b);
	if (stopped) free(__atomic_exchange_n(&deferred_scan, j, __ATOMIC_ACQ_REL));
	else free(j);
}

BB_MENU_CODE void bb_room_walls_requeue_deferred_scan(void)
{
	if (!__atomic_load_n(&deferred_scan, __ATOMIC_ACQUIRE)) return;
	scan_job *j = __atomic_exchange_n(&deferred_scan, NULL, __ATOMIC_ACQ_REL);
	if (!j) return;
	j->launch_epoch = bb_launch_requests();
	bb_later(BB_JOB_ROOM_BOARD, scan, j);
}

// "Crash Bandicoot (USA)" -> "Crash Bandicoot"; no title: the file's name
static void clean_title(char *out, size_t cap, const char *title, const char *path)
{
	const char *s = title && title[0] ? title : (strrchr(path, '/') ? strrchr(path, '/') + 1 : path);
	ui_copy_text(out, cap, s);
	if (!(title && title[0])) { char *dot = strrchr(out, '.'); if (dot) *dot = 0; }
	char *p = strstr(out, " (");
	if (!p) p = strstr(out, " [");
	if (p && p > out) *p = 0;
}

void room_walls_game_ended(const bb_system_t *system, const char *path, const char *title)
{
	if (!system || !path || !path[0]) return;
	scan_job *j = calloc(1, sizeof(scan_job));
	if (!j) return;
	snprintf(j->game, sizeof(j->game), "%s", path);
	clean_title(j->title, sizeof(j->title), title, path);
	j->ended = (uint32_t)time(NULL);
	if (system->save) {   // the shared save service: the session's own state files
		const char *base = bb_save_last_base();
		if (base && base[0]) snprintf(j->base, sizeof(j->base), "%s", base);
	} else if (!strcmp(g_cfg.last_game_path, path) && g_cfg.last_game_state[0]) {   // PS1
		j->ps1 = true;
		bbp_path(j->base, sizeof(j->base), BBP_STATE_BASE, BBP_LOOSE(g_cfg.last_game_state), 0, NULL);
#if BB_PS1_FOLDERS
		if (system->shell) j->moved = system->shell->legacy_continue;
#endif
	}
	free(__atomic_exchange_n(&deferred_scan, NULL, __ATOMIC_ACQ_REL));
	j->launch_epoch = bb_launch_requests();
	bb_later(BB_JOB_ROOM_BOARD, scan, j);   // after the game's own saves (one thread, in order)
}
