/* The later thread and a job the player waits on (the hands after a game): it goes ahead of bookkeeping
 * queued after the last progress job, by the kind table the code exports
 * (bb_save.h BB_LATER_KINDS: one job of every kind is queued, so a new kind is covered when it is added); the real
 * return to the shelf; and every job, passed or not, runs once.
 *   later_first   order checked, every job ran once */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "bb_save.h"

void log_printf(const char *format, ...) { (void)format; }
bool breadbox_import_busy(void) { return false; }
static char order[64];
static int n;
static void note(void *arg) { order[n++] = (char)(intptr_t)arg; }
static void slow(void *arg) { usleep(200000); note(arg); }   /* holds the thread: the rest is still queued below it */
static void read_mark(bb_later_file *r) { note((void *)(intptr_t)r->path[strlen(r->path) - 1]); }   /* the file's last letter */
static void file(const char *name) { FILE *f = fopen(name, "wb"); assert(f && fputs("x", f) >= 0 && !fclose(f)); }
static int ran(const char *want)
{
	order[n] = 0;
	if (strcmp(order, want)) { fprintf(stderr, "later_first: ran %s, want %s\n", order, want); return 0; }
	return 1;
}

int main(void)
{
	/* every kind: classified (0 or 1); one job of each queued, then the hands' file and its arithmetic */
	char want[64] = "0", queued[64] = "";
	size_t progress_end = 0;
	n = 0;
	bb_later(BB_JOB_STATE, slow, (void *)'0');
	for (int k = 0; k < BB_JOB_KINDS; k++) {
		assert(bb_later_progress[k] == 0 || bb_later_progress[k] == 1);
		if (k == BB_JOB_HANDS) continue;   /* an earlier hands job: below */
		char c = (char)('a' + k);
		bb_later((bb_later_kind)k, note, (void *)(intptr_t)c);
		strncat(queued, &c, 1);
		if (bb_later_progress[k]) progress_end = strlen(queued);
	}
	file("lf.hands-H");
	bb_later_file hands = { "lf.hands-H", NULL, 0, 0, read_mark };
	bb_later_read_first(&hands);
	bb_later_task cpu = { note, (void *)'T', 0 };
	bb_later_do_first(&cpu);
	strncat(want, queued, progress_end);
	strcat(want, "HT"); strcat(want, queued + progress_end);
	bb_save_settle();
	assert(ran(want));   /* behind the last progress write, each kind once and in its order */
	free(hands.buf);
	/* the real return to the shelf (main.c after run(), bb_platform_restore_menu, the shelf's first frames): the
	 * game's Continue state, the play log, the last picture, the Room's board and poster reads, the board job, the
	 * cartridge hint, the music read, a page turn's back read and its release (page_turn.c back_read); then the
	 * hands' file, its props file and their arithmetic */
	const char *names[] = { "lf.board-b", "lf.poster-o", "lf.music-m", "lf.back-k", "lf.hands-H", "lf.props-p" };
	for (int i = 0; i < 6; i++) file(names[i]);
	n = 0;
	bb_later(BB_JOB_STATE, slow, (void *)'0');
	bb_later(BB_JOB_STATE, note, (void *)'S');
	bb_later(BB_JOB_PLAYLOG, note, (void *)'L');
	bb_later(BB_JOB_LAST_PICTURE, note, (void *)'P');
	bb_later_file board = { names[0], NULL, 0, 0, read_mark }, poster = { names[1], NULL, 0, 0, read_mark },
	              music = { names[2], NULL, 0, 0, read_mark }, back = { names[3], NULL, 0, 0, read_mark },
	              pre = { names[4], NULL, 0, 0, read_mark }, props = { names[5], NULL, 0, 0, read_mark };
	bb_later_read(BB_JOB_ROOM_READ, &board);
	bb_later_read(BB_JOB_ROOM_READ, &poster);
	bb_later(BB_JOB_ROOM_BOARD, note, (void *)'B');
	bb_later(BB_JOB_CART_HINT, note, (void *)'A');
	bb_later_read(BB_JOB_MUSIC, &music);
	bb_later_read(BB_JOB_PAGE_BACK, &back);
	bb_later(BB_JOB_PAGE_BACK, note, (void *)'U');   /* rd_unref: after its read */
	bb_later_read_first(&pre);
	bb_later_read_first(&props);
	bb_later_task cpu2 = { note, (void *)'T', 0 };
	bb_later_do_first(&cpu2);
	bb_save_settle();
	assert(ran("0SHpTLPboBAmkU"));   /* the hands right after the save, in their order; the rest after, in theirs */
	bb_later_file *all[] = { &board, &poster, &music, &back, &pre, &props };
	for (int i = 0; i < 6; i++) { assert(bb_later_state(all[i]) == BB_LATER_DONE); free(all[i]->buf); remove(names[i]); }
	/* a save queued after the bookkeeping: never passed */
	file("lf.hands-H");
	n = 0;
	bb_later(BB_JOB_STATE, slow, (void *)'0');
	bb_later(BB_JOB_LAST_PICTURE, note, (void *)'P');
	bb_later(BB_JOB_POSTCARD, note, (void *)'S');
	bb_later(BB_JOB_PAGE_BACK, note, (void *)'K');
	bb_later_file h2 = { "lf.hands-H", NULL, 0, 0, read_mark };
	bb_later_read_first(&h2);
	bb_save_settle();
	assert(ran("0PSHK"));
	free(h2.buf);
	remove("lf.hands-H");
	/* a game's move: Home's Continue and the slot lookups read nothing while it is queued or running, and read again after */
	unsigned e0 = bb_later_epoch();
	n = 0;
	bb_later(BB_JOB_GAME_MOVE, slow, (void *)'M');
	assert(bb_later_epoch() != e0 && !bb_later_continue_idle());
	unsigned e1 = bb_later_epoch();
	bb_save_settle();
	assert(ran("M") && bb_later_continue_idle() && bb_later_epoch() != e1);
	puts("later_first: the hands go ahead of every job but progress writes (all kinds, the real shelf return), never ahead of a save; every job ran once");
	return 0;
}
