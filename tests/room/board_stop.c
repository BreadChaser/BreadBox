/* Host test for room_walls.c BB_JOB_ROOM_BOARD launch cancellation:
 * stopping at entry, between thumbnails, or before safe_begin leaves the
 * existing board.dat byte-identical and runs again on the next return. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <time.h>
#include <unistd.h>
#include "ui_format.h"
#include "app_config.h"
#include "bb_after_game.h"
#include "bb_registry.h"
#include "bb_save.h"
#include "bb_slots.h"
#include "room_walls.h"
#include "safefile.h"
#include "../common/test_tmpdir.h"

#define BB_MENU_CODE
#define BB_LATE_BSS
#define SYSCLOCK_ARM11 268111856ULL
typedef uint64_t u64;
static u64 svcGetSystemTick(void) { return 0; }
static int damaged, unreadable;
void log_printf(const char *fmt, ...)
{
	if (strstr(fmt, "skipped damaged")) damaged++;
	if (strstr(fmt, "board read failed")) unreadable++;
}

psx3d_config g_cfg;
static volatile unsigned board_gen = 1;
static void *deferred_scan;
static unsigned launch_req;
unsigned bb_launch_requests(void) { return __atomic_load_n(&launch_req, __ATOMIC_ACQUIRE); }

static char board_path[300];
#ifdef bbp_board_file
#undef bbp_board_file
#endif
const char *bbp_board_file(void) { return board_path; }
#define BOARD_FILE bbp_board_file()

static char last_base[512];
const char *bb_save_last_base(void) { return last_base; }
#ifndef bbp_family_blocked
bool bbp_family_blocked(bool write) { (void)write; return false; }
#endif
#if BB_PROGRESS_PATHS
int bbp_shared_state_path(char *out, size_t cap, const char *base, unsigned slot, const char *suffix)
{
	return snprintf(out, cap, "%s.state%u%s", base, slot, suffix ? suffix : "");
}
#endif
#if BB_PS1_FOLDERS
bool bbp_new_state_base(const char *base) { (void)base; return false; }
#endif
int bbp_path(char *out, size_t cap, bbp_kind kind, const bbp_game *game, unsigned n, const char *suffix)
{
	(void)kind; (void)n; (void)suffix;
	return snprintf(out, cap, "%s", game && game->key ? game->key : "");
}

static void (*queued_fn)(void *);
static void *queued_arg;
static unsigned queued_count;
void bb_later(bb_later_kind kind, void (*fn)(void *), void *arg)
{
	assert(kind == BB_JOB_ROOM_BOARD && fn && !queued_fn);
	queued_fn = fn;
	queued_arg = arg;
	queued_count++;
}

static unsigned thm_opens;
static unsigned bump_on_thm_open;
static bool fail_board;
FILE *__real_fopen(const char *path, const char *mode);
FILE *__wrap_fopen(const char *path, const char *mode)
{
	if (fail_board && !strcmp(path, board_path) && *mode == 'r') { errno = EIO; return NULL; }
	if (path && strstr(path, ".thm") && mode && mode[0] == 'r') {
		thm_opens++;
		if (bump_on_thm_open && thm_opens == bump_on_thm_open)
			__atomic_add_fetch(&launch_req, 1, __ATOMIC_ACQ_REL);
	}
	return __real_fopen(path, mode);
}

#include "room_board_scan.inc"

static void run_queued(void)
{
	assert(queued_fn);
	void (*fn)(void *) = queued_fn;
	void *arg = queued_arg;
	queued_fn = NULL;
	queued_arg = NULL;
	fn(arg);
}

static void write_bbthumb(const char *path, uint32_t saved)
{
	uint8_t hd[24] = { 'B', 'B', 'T', 'H', 'U', 'M', 'B', '1' };
	hd[12] = (uint8_t)saved; hd[13] = (uint8_t)(saved >> 8);
	hd[14] = (uint8_t)(saved >> 16); hd[15] = (uint8_t)(saved >> 24);
	hd[20] = 4; hd[22] = 4; /* 4x4 RGB565 */
	uint16_t px[16];
	for (int i = 0; i < 16; i++) px[i] = (uint16_t)(0x1234 + i);
	FILE *f = __real_fopen(path, "wb");
	assert(f && fwrite(hd, 1, sizeof hd, f) == sizeof hd && fwrite(px, 2, 16, f) == 16 && !fclose(f));
}

static uint8_t *slurp(const char *path, size_t *len)
{
	FILE *f = __real_fopen(path, "rb");
	assert(f);
	assert(!fseek(f, 0, SEEK_END));
	long n = ftell(f);
	assert(n > 0 && !fseek(f, 0, SEEK_SET));
	uint8_t *buf = malloc((size_t)n);
	assert(buf && fread(buf, 1, (size_t)n, f) == (size_t)n && !fclose(f));
	*len = (size_t)n;
	return buf;
}

static void assert_board_identical(const uint8_t *want, size_t want_len)
{
	size_t got_len = 0;
	uint8_t *got = slurp(board_path, &got_len);
	assert(got_len == want_len && !memcmp(got, want, want_len));
	free(got);
}

int main(void)
{
	char tmp[256];
	assert(test_mkdtemp(tmp, sizeof tmp, "room-board-stop"));
	snprintf(board_path, sizeof board_path, "%s/board.dat", tmp);
	snprintf(last_base, sizeof last_base, "%s/game1", tmp);

	bb_save_ops save_ops = {0};
	bb_system_t sys = { .id = "gba", .save = &save_ops };

	/* 1. Baseline write creates board.dat with Game 1. */
	room_walls_game_ended(&sys, "sdmc:/roms/game1.gba", "Game One (USA)");
	run_queued();
	assert(board_gen == 2 && !deferred_scan);
	size_t orig_len = 0;
	uint8_t *orig = slurp(board_path, &orig_len);

	/* A failed read must not turn an existing board into a fresh one. */
	fail_board = true;
	room_walls_game_ended(&sys, "sdmc:/roms/game2.gba", "Game Two (USA)");
	run_queued();
	fail_board = false;
	assert(board_gen == 2 && unreadable == 1);
	assert_board_identical(orig, orig_len);

	/* Prepare Game 2 thumbnails for slot 0 and Continue. */
	snprintf(last_base, sizeof last_base, "%s/game2", tmp);
	char thm0[600], thmc[600];
	snprintf(thm0, sizeof thm0, "%s.state%d.thm", last_base, bb_slot_file(0));
	snprintf(thmc, sizeof thmc, "%s.state%d.thm", last_base, BB_SLOT_CONTINUE);
	write_bbthumb(thm0, 1797000100u);
	write_bbthumb(thmc, 1797000200u);

	/* 2. Stop at entry: launch arrives before scan() starts. */
	thm_opens = 0; bump_on_thm_open = 0;
	room_walls_game_ended(&sys, "sdmc:/roms/game2.gba", "Game Two (USA)");
	__atomic_add_fetch(&launch_req, 1, __ATOMIC_ACQ_REL);
	run_queued();
	assert(thm_opens == 0 && board_gen == 2 && deferred_scan != NULL);
	assert_board_identical(orig, orig_len);

	/* 3. Requeue on return, then stop between thumbnails (after slot 0 header). */
	bb_room_walls_requeue_deferred_scan();
	assert(queued_fn && !deferred_scan);
	thm_opens = 0; bump_on_thm_open = 1;
	run_queued();
	assert(thm_opens == 1 && board_gen == 2 && deferred_scan != NULL);
	assert_board_identical(orig, orig_len);

	/* 4. Requeue on return, then stop on the final thumbnail read (before safe_begin). */
	bb_room_walls_requeue_deferred_scan();
	thm_opens = 0; bump_on_thm_open = 4; /* slot 0 hdr+px, continue hdr+px */
	run_queued();
	assert(board_gen == 2 && deferred_scan != NULL);
	assert_board_identical(orig, orig_len);

	/* 5. Next return to the room without another launch completes and updates board.dat. */
	bb_room_walls_requeue_deferred_scan();
	thm_opens = 0; bump_on_thm_open = 0;
	run_queued();
	assert(board_gen == 3 && !deferred_scan);
	size_t next_len = 0;
	uint8_t *next = slurp(board_path, &next_len);
	room_board b = {0};
	assert(room_board_read(&b, next, next_len) && b.n >= 3);
	/* A bad kind in the first record does not prevent the next ticket or cost another record. */
	int count = b.n;
	next[8] = 255;
	FILE *f = fopen(board_path, "wb");
	assert(f && fwrite(next, 1, next_len, f) == next_len && !fclose(f));
	free(next);
	last_base[0] = 0;
	room_walls_game_ended(&sys, "sdmc:/roms/game3.gba", "Game Three");
	run_queued();
	assert(damaged == 1 && board_gen == 4);
	next = slurp(board_path, &next_len);
	room_board updated;
	assert(room_board_read(&updated, next, next_len) && updated.n == count);
	assert(room_board_time(&updated, ROOM_CARD_PLAYED, 0, "sdmc:/roms/game3.gba"));
	for (int i = 1; i < count; i++) {
		room_card *c = &b.card[i];
		assert(room_board_time(&updated, c->kind, c->slot, c->game) == c->time);
	}
	free(next);
	free(orig);

	/* Cleanup temp files. */
	remove(thm0); remove(thmc); remove(board_path);
	rmdir(tmp);
	puts("room_walls: launch stops board scan early, keeps board.dat byte-identical, resumes on return PASS");
	return 0;
}
