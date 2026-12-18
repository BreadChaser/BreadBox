// Menu work kept for after a game: a system posts it while a game launches, and once the Collection has been revealed
// after the game it goes to the save service's later thread (bb_later_try in bb_save.h; a refused job waits for the next
// return), which is waited for before the next game starts and at exit. Two kinds: a cache that is only written
// (the cartridge hint), and a game's move into its folder (posted idle: it runs only when the game's final saves are all
// written and none failed, and checks for a launch or close at safe boundaries).
// Nothing of it runs or is alive while a game runs. A piece lost to a power cut is a cache not written, or a game that
// uses its released files before commit or finishes installing its folder after commit.
#ifndef BB_AFTER_GAME_H
#define BB_AFTER_GAME_H

/* launches that have asked background work to stop so far (a running move compares); host builds have none */
unsigned bb_launch_requests(void);
void bb_launch_note_closing(void);   /* the app is closing: counted as a launch request, so every running move stops */

#if defined(__3DS__) || defined(__arm__)
void bb_after_game_post(void (*work)(void));   // replaces a piece still waiting
void bb_after_game_post_idle(void (*work)(void));   // the same, run only once the game's final saves are all written and none failed (reposted after retry or on the next return)
void bb_after_game_reveal(void);               // the Collection's first frame after a game
#else
/* Host builds: no later thread; the work stays unwritten (a host test runs it itself). */
static inline void bb_after_game_post(void (*work)(void)) { (void)work; }
static inline void bb_after_game_post_idle(void (*work)(void)) { (void)work; }
static inline void bb_after_game_reveal(void) {}
#endif

#endif
