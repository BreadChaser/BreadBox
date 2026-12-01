#ifndef BREADBOX_POSTCARD_FILL_H
#define BREADBOX_POSTCARD_FILL_H
/* One postcard's files read off the menu thread while its board keeps drawing and answering (postcard_fill.c).
 * A board puts this first in its own job (the card's info and picture buffer follow) and reads one card at a
 * time: start, then each frame done() until it has finished; wait() before anything else touches the card's
 * files, uses the job's buffer, or the board closes. card < 0: no read going.
 * While a board is open (pc_fill_guard), Home, sleep and exit first wait for its read, so no read is in
 * flight while the app is suspended or the save barriers run; suspended counts those events. */
#include <stdbool.h>

typedef struct pc_fill_job {
	void (*read)(struct pc_fill_job *job);   /* on the reader thread: this card's reads into the job */
	int card;
	int finished;
	void *thread;
	unsigned suspended;   /* Home, sleep or exit came while the board was open (the guard's count) */
	const int *toss_state; /* board-owned save task state, valid until unguard */
} pc_fill_job;

void pc_fill_start(pc_fill_job *job, int card, void (*read)(pc_fill_job *job));
bool pc_fill_done(pc_fill_job *job);   /* true: finished (or none going); the job is the board's again */
void pc_fill_wait(pc_fill_job *job);   /* until it has finished */
void pc_fill_guard(pc_fill_job *job);   /* the board opened: suspend and exit wait for its read first */
void pc_fill_unguard(void);             /* the board closed (after its last wait) */

#endif
