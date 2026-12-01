/* Menu work kept for after a game (bb_after_game.h). */
#include "bb_after_game.h"
#include "bb_save.h"
#include "cold_code.h"
BB_MENU_OBJECT;

static void (*waiting)(void);

static void run(void *arg)
{
    ((void (*)(void))arg)();
}

void bb_after_game_post(void (*work)(void))
{
    __atomic_store_n(&waiting, work, __ATOMIC_RELEASE);
}

void bb_after_game_reveal(void)
{
    void (*work)(void) = __atomic_exchange_n(&waiting, NULL, __ATOMIC_ACQ_REL);
    if (work) bb_later(run, (void *)work);
}
