/* Menu work kept for after a game (bb_after_game.h). */
#include "bb_after_game.h"
#include "bb_save.h"
#include "cold_code.h"
#include <stdbool.h>
BB_MENU_OBJECT;

/* Two pieces wait at most: the cartridge hint cache and a game's move into its folder. */
enum { PIECES = 2 };
static void (*waiting[PIECES])(void);
static bool needs_idle[PIECES];

static void post(void (*work)(void), bool idle)
{
    unsigned slot = PIECES - 1;
    for (unsigned i = 0; i < PIECES; i++) {
        void (*w)(void) = __atomic_load_n(&waiting[i], __ATOMIC_ACQUIRE);
        if (w == work) { slot = i; break; }
        if (!w) slot = i;
    }
    needs_idle[slot] = idle;
    __atomic_store_n(&waiting[slot], work, __ATOMIC_RELEASE);
}

static void run(void *arg)
{
    ((void (*)(void))arg)();
}

/* A piece that needs the game's final saves written (a move into its folder), run on the later queue behind the
 * session's own end job: it never waits. Not settled (a failed final write is kept for the player's retry): the piece
 * goes back to waiting and is queued again when the retry has written (bb_save.c) or at the game's next return. */
static void run_settled(void *arg)
{
    void (*work)(void) = (void (*)(void))arg;
    if (bb_save_session_settled()) work();
    else post(work, true);
}

void bb_after_game_post(void (*work)(void)) { post(work, false); }
void bb_after_game_post_idle(void (*work)(void)) { post(work, true); }

void bb_after_game_reveal(void)
{
    for (unsigned i = 0; i < PIECES; i++) {
        void (*work)(void) = __atomic_load_n(&waiting[i], __ATOMIC_ACQUIRE);
        if (!work) continue;
        bool settled = needs_idle[i];
        work = __atomic_exchange_n(&waiting[i], NULL, __ATOMIC_ACQ_REL);
        if (!work) continue;
        /* an optional job: a full queue or a thread that did not start never runs it here (the shelf's thread) */
        if (!bb_later_try(settled ? BB_JOB_GAME_MOVE : BB_JOB_CART_HINT, settled ? run_settled : run, (void *)work))
            post(work, settled);
    }
}
