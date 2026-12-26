// PS1 memory cards on the SD card, crash-safe (cards.c)
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include "history.h"

static inline size_t card_prefix(size_t size)
{return size==128*1024+64?64:size==128*1024+3904?3904:0;}
static inline bool card_size_known(long n)   // a raw card, or one with a header (DexDrive, VGS)
{
	return n == 128 * 1024 || (n > 0 && card_prefix((size_t)n));
}

// cards.c - memory cards on the SD card, crash-safe
void cards_begin(const char *srm_path);   // read the cards and settle the pad before the launch decision
void cards_session_started(void);        // the accepted local launch can now snapshot its cards
bool cards_check(void);                   // write changed cards; true if one was
typedef enum { CARD_WRITE_CLEAN, CARD_WRITE_SAVED, CARD_WRITE_FAILED } card_write_result;
card_write_result cards_finalize(void); /* retains failures in shared final-save owner */
card_write_result cards_save_now(void);                // leaving, sleep, HOME, pause menu
#ifdef __3DS__
bool cards_play_pending(void);
bool cards_pause_save_start(void);
bool cards_pause_save_pending(void);
#endif
void cards_end(void);
// A card that could not be loaded when the game started (the game then runs
// on an empty stand-in): emu.c asks the player before the game runs.
/* CARD_TROUBLE_SLOT: a Save Slots playthrough has no copy of its own of a shared card: never opened, never retried */
typedef enum { CARD_TROUBLE_NONE, CARD_TROUBLE_MEMORY, CARD_TROUBLE_DAMAGED, CARD_TROUBLE_SLOT } card_trouble_t;
card_trouble_t cards_trouble(char *label, size_t len);   // the first one, its name
bool cards_retry(void);                   // read them again; true: all loaded now
void cards_accept(void);                  // play on (a damaged file stays as .bad)
bool cards_trouble_backup(hist_entry_t *copy);        // its newest good copy in Backups
bool cards_trouble_restore(const hist_entry_t *copy); // put it back; true: all loaded now
// The question before the game runs (card_question.c), until every card is loaded or the
// player chose; false: the player quit, or the system closed the app inside the dialog.
bool cards_question(void);
int card_saves(const void *card, size_t size);   // saves on a PS1 card image
// save backups of the cards (history.h): which group/ext a card's copies use
bool cards_backup_group(int i, char *group, size_t glen, char *ext, size_t elen, const char **label);
typedef struct {
	hist_entry_t e;
	int card;
	const char *label;
	int saves;
} card_copy_t;
enum { CARD_SAVES_UNREAD = -2 };
typedef enum { CARD_LIST_READY, CARD_LIST_UNAVAILABLE, CARD_LIST_PARTIAL } card_list_result;
/* The caller frees the list, including any rows from a partial listing. */
card_list_result cards_list(card_copy_t **out, int *count);
int cards_copy_saves(card_copy_t *copy);  // cached for this listing, -1 when unreadable
typedef enum { CARD_RESTORE_REFUSED, CARD_RESTORE_WRITE_FAILED, CARD_RESTORE_DONE } card_restore_result;
card_restore_result cards_put_back(const hist_entry_t *copy);   // restart only on DONE
int cards_saves_now(int i);
