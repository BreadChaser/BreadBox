#ifndef BB_BACKUP_SHEET_H
#define BB_BACKUP_SHEET_H
#include "memory_cards.h"

/* Borrowed only for the duration of the modal visit. No shelf or library
 * pointers cross this boundary. Copy the selection before unmapping. */
typedef struct {
 const char *group, *current;
 hist_probe probe;
 bool ps1;
 hist_entry_t *choice;
 const unsigned *suspended;
 size_t battery_bytes; /* active cartridge RAM, zero when absent */
 hist_preview preview; /* NULL uses the cartridge reader in the image. */
} backup_request;

typedef enum { BACKUP_BACK, BACKUP_POSTCARDS, BACKUP_STATE, BACKUP_GAME, BACKUP_READY, BACKUP_UNAVAILABLE } backup_result;
/* NULL preflights the sealed image without touching the SD save history. */
backup_result backup_open(const backup_request *request);
backup_result bb_save_backups(hist_entry_t *choice,const unsigned *suspended,backup_result (*open_sheet)(const backup_request *));

enum { BACKUP_STATES=2*HIST_RING, BACKUP_BATTERIES=HIST_RING+1+HIST_CARD_DAYS+HIST_CARD_PINS };
typedef struct {
 hist_entry_t states[BACKUP_STATES];
 union { hist_entry_t batteries[BACKUP_BATTERIES]; card_copy_t *cards; } game;
 int points, copies;
 bool unavailable;
 bool ps1;
 card_list_result status;
} backup_inventory;

typedef struct {
 __typeof__(history_older) *points;
 __typeof__(history_game_saves) *batteries;
 __typeof__(cards_list) *cards;
 void (*release)(void *);
} backup_reader;

void backup_scan(backup_inventory *,const backup_request *,const backup_reader *);
void backup_release(backup_inventory *,const backup_reader *);
const hist_entry_t *backup_row(const backup_inventory *,int);
#endif
