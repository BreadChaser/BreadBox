// Menu work kept for after a game: a system posts it while a game launches (a cache it can write later), and once
// the Collection has been revealed after the game it goes to the save service's later thread (bb_later in bb_save.h),
// which runs below the menu and is waited for before the next game starts and at exit. Nothing of it runs or is
// alive while a game runs. A piece lost to a power cut is only a cache not written.
#ifndef BB_AFTER_GAME_H
#define BB_AFTER_GAME_H

#ifdef __3DS__
void bb_after_game_post(void (*work)(void));   // replaces a piece still waiting
void bb_after_game_reveal(void);               // the Collection's first frame after a game
#else
/* Host builds: no later thread; the work stays unwritten (a host test runs it itself). */
static inline void bb_after_game_post(void (*work)(void)) { (void)work; }
static inline void bb_after_game_reveal(void) {}
#endif

#endif
