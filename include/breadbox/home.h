// The main menu (home.c)
#pragma once
#include <stdbool.h>
#include <stddef.h>

// home.c - the main menu BreadBox opens to
typedef struct {
	char save[256];    // save name for emu_run_game ("" = NULL)
	char title[256];   // title for emu_run_game ("" = NULL)
	bool resume;       // load the Continue auto-save without asking
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
	unsigned slot;     // Save Slots: the slot this Continue plays (the one Home shows; 0: the Active slot)
#endif
} home_launch_t;
enum { HOME_QUIT, HOME_AGAIN, HOME_LIBRARY, HOME_PLAY, HOME_FOLDERS };
int home_run(bool have_games, char *path, size_t len, home_launch_t *out);

void home_startup_picture(bool setup);   // both buffers, with the notebook only for a first scan
// Library with no games: 0 quit, 1 main menu, 2 folder browser, 3 look again
int home_empty_library_run(void);

// Request a fresh Continue snapshot after the saved game or its slot changes.
void cont_request_refresh(void);
void home_clean_title(const char *title, char *out, size_t cap);
void home_note_game(const char *path, const char *save_name, const char *title, const char *state_name);
