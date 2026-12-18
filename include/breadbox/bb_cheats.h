#ifndef BB_CHEATS_H
#define BB_CHEATS_H
#include "bb_progress_build.h"
#include <stdbool.h>
#include <stdint.h>
#include "bb_cheatdb.h"
/* A game's cheats, kept in <sdmc>/cheats/<system>/<key>.cht (RetroArch .cht, enabled flags in the same file).
 * While a game runs nothing of the file is in memory (the core holds the codes that are on). The cheats screen reads the
 * file whole, lists its entries as a view of the bytes, and adds the bundled list for the game (bb_cheatdb.h), read from
 * the packed file row by row: bb_cheats_enter opens it, bb_cheats_leave closes it and frees both. A switch or an added
 * code edits the file's own bytes (one enable value, lines appended); nothing else in the file is touched. A bundled
 * cheat that is switched on is written here as the player's own. Rows are the player's entries first, then the bundled ones. */
struct bb_cheats_view;   /* the player's file as it is read while a cheats screen is open (bb_cheats.c) */
typedef struct {
 struct bb_cheats_view *v;                   /* NULL while a game runs: only the core holds what is on */
 uint16_t *forced;unsigned nforced;          /* rows the core was told are off though the file says on (the file could not be saved) */
 const char *db_path;
#ifdef BB_CHEAT_EXTENDED_KEY
 union { uint8_t db_key[4];const uint8_t *db_extended_key; };
 bool has_db,has_extended_key;
#else
 uint8_t db_key[4];bool has_db;
#endif
 bb_cheatlist *list;                         /* the bundled list while the screen is open */
 char *path;                                 /* the player's file, made when a game's cheats are opened (NULL: none) */
 unsigned max_active;                        /* the core's limit of cheats on at once */
 bool (*valid)(const char *);                /* the core's check of a code before it can go on (NULL: none) */
 const char *refused;                        /* why the last toggle did nothing (NULL: the SD card) */
 bool unavailable;                           /* the bundled list or the player's file could not be loaded (memory, damaged file) */
 void (*reset)(void);void (*set)(unsigned,bool,const char *);
} bb_cheats;
/* A running game keeps at most this much text of bundled cheats that are on (each code and its description). */
#define BB_CHEATS_ON_BYTES (64u<<10)
#define BB_CHEATS_PATH 192
/* db_path/db_key: the bundled list (db_key: 4 bytes; NULL: none). max_active 0: no limit. Reads the player's file only. */
void bb_cheats_open(bb_cheats *,const char *sys,const char *key,void (*reset)(void),void (*set)(unsigned,bool,const char *),
 const char *db_path,const uint8_t *db_key,unsigned max_active);
/* The same with the core's validator: a code it refuses is never switched on or added, and a refused one in the file loads off. */
void bb_cheats_open_with(bb_cheats *,const char *sys,const char *key,void (*reset)(void),void (*set)(unsigned,bool,const char *),
 const char *db_path,const uint8_t *db_key,unsigned max_active,bool (*valid)(const char *));
#if BB_PROGRESS_PATHS
struct bbp_game;
struct bbp_playthrough;
void bb_cheats_open_game(bb_cheats *,const struct bbp_game *,void (*reset)(void),void (*set)(unsigned,bool,const char *),
                     const char *db_path,const uint8_t *db_key,unsigned max_active,bool (*valid)(const char *));
void bb_cheats_open_slot(bb_cheats *,const struct bbp_playthrough *,void (*reset)(void),void (*set)(unsigned,bool,const char *),
                     const char *db_path,const uint8_t *db_key,unsigned max_active,bool (*valid)(const char *));
#endif
void bb_cheats_open_checked(bb_cheats *,const char *sys,const char *key,void (*reset)(void),void (*set)(unsigned,bool,const char *),
 bool (*valid)(const char *));
#ifdef BB_CHEAT_EXTENDED_KEY
/* The caller owns the database key for the session. The player's file still uses key. */
struct bbp_game;
void bb_cheats_open_attached(bb_cheats *,const struct bbp_game *,void (*reset)(void),
 void (*set)(unsigned,bool,const char *),const char *db_path,const uint8_t db_key[16],
 unsigned max_active,bool (*valid)(const char *));
#endif
#define BB_CHEATS_REFUSED_CODE "This game cannot run that code."
void bb_cheats_close(bb_cheats *);
/* The cheats screen opens and closes the bundled list. */
void bb_cheats_enter(bb_cheats *);
void bb_cheats_leave(bb_cheats *);
unsigned bb_cheats_count(const bb_cheats *);
const char *bb_cheats_label(bb_cheats *,unsigned i);   /* whole name; valid until 16 other rows have been asked for */
bool bb_cheats_enabled(const bb_cheats *,unsigned i);
int bb_cheats_nth_on(const bb_cheats *,unsigned n);    /* the row of the n-th cheat applied (the order bb_cheats_apply uses), -1 */
bool bb_cheats_toggle(bb_cheats *,unsigned);
void bb_cheats_force_off(bb_cheats *,unsigned);   /* row off in memory whatever the SD card says */
bool bb_cheats_add(bb_cheats *,const char *,const char *);
void bb_cheats_apply(bb_cheats *);
/* The line for a toggle that did nothing. */
const char *bb_cheats_refusal(const bb_cheats *);
/* What row i is, for the top screen ("CodeBreaker"). */
const char *bb_cheats_note(bb_cheats *,unsigned i);
#endif
