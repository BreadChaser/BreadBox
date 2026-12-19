/* The bundled cheat lists (romfs:/cheats/<system>.bbc, written by tools/cheats/pack.py).
 * One file per system: a sorted index of games; a game is a table of blocks, each block about 4 KiB of lines that is
 * compressed on its own. Nothing here holds a game's whole list in memory: a list keeps the games' small block tables,
 * a row cache and two or three inflated blocks; a row or a code is read from the file when it is asked for. */
#ifndef BB_CHEATDB_H
#define BB_CHEATDB_H
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stddef.h>

#define BB_CHEATDB_MAX_KEY 128
#define BB_CHEATDB_MAX_BLOCK (64u << 10)   /* sanity bound on one block's text (the largest shipped is 9.4 KB) */
#define BB_CHEATDB_MAX_BLOCKS 4096         /* blocks in one game's table (the most shipped is 128) */
#define BB_CHEAT_PACK_MAX (4u << 20)
#define BB_CHEAT_PACK_ENTRIES 32768u
#define BB_CHEATDB_ROW_TEXT 256            /* a row's description, with its end (the longest shipped is 211 bytes) */

enum { BB_CHEATDB_PACK, BB_CHEATDB_PREVIOUS, BB_CHEATDB_BUILTIN };   /* which file bb_cheatdb_open_list opened */

typedef struct {
 FILE *file;
 struct bb_cheatdb_read_cache *read_cache;
 uint32_t key_len, count, index_offset, data_offset, file_size;
 uint8_t source;   /* BB_CHEATDB_*: record numbers of one file mean nothing in another */
} bb_cheatdb;

/* Open and check the header (magic, version, sizes, index and data inside the file). false: missing or damaged. */
bool bb_cheatdb_open(bb_cheatdb *db, const char *path);
/* Only sections advertised by a checked installed pack may be opened from SD. With
 * no such section the only open is the built-in file. Call from the main thread. */
enum { BB_CHEAT_PACK_PS1 = 1, BB_CHEAT_PACK_GBA = 2, BB_CHEAT_PACK_GB = 4, BB_CHEAT_PACK_NES = 8 };
void bb_cheatdb_set_packs(unsigned current, unsigned previous);
/* Start *next at BB_CHEATDB_PACK. Retry only when an open or a later read failed.
 * A valid database with no match is a definitive answer. */
bool bb_cheatdb_open_next(bb_cheatdb *db, const char *builtin_path, unsigned *next);
bool bb_cheatdb_open_list(bb_cheatdb *db, const char *builtin_path);
/* Distinguishes a valid index miss from a failed read. */
int bb_cheatdb_find_checked(bb_cheatdb *db, const uint8_t key[4], uint32_t *record);
/* Check a downloaded list with the menu's reader. Start with a zeroed cursor.
 * MORE keeps the file open for the next slice. Any other result closes it. */
typedef struct {
 bb_cheatdb db;
 uint32_t record, block;
 uint8_t key[BB_CHEATDB_MAX_KEY];
} bb_cheatdb_cursor;
enum bb_cheatdb_check { BB_CHEATDB_MORE, BB_CHEATDB_VALID, BB_CHEATDB_DAMAGE, BB_CHEATDB_IO };
enum bb_cheatdb_check bb_cheatdb_verify(const char *path, const char *types, unsigned key_len,
 bb_cheatdb_cursor *cursor, bool (*yield)(void));
#ifdef BB_CHEAT_EXTENDED_KEY
int bb_cheatdb_find_extended(bb_cheatdb *db, const uint8_t key[16], uint32_t *record);
#endif
void bb_cheatdb_close(bb_cheatdb *db);
/* Index record i: its key (key_len bytes). */
bool bb_cheatdb_record(bb_cheatdb *db, uint32_t i, uint8_t *key);
/* Binary search of a database with 4-byte keys (game code, or ROM CRC-32 big endian): the record's number. */
bool bb_cheatdb_find(bb_cheatdb *db, const uint8_t key[4], uint32_t *record);
/* How many entries record i lists. */
bool bb_cheatdb_entries(bb_cheatdb *db, uint32_t i, uint32_t *entries);

/* The same cheat is spelled the same way everywhere: a 64-bit hash of its code ignoring case and spaces. The packed
 * lists do not store it; remembered switches and "the player has this code already" use it. */
uint64_t bb_cheat_hash(const char *code);

/* A cheat list: one or more of a database's games, read on demand. Open it for the cheats screen and close it after;
 * a running game keeps only the codes that are on. `hide`: hashes (sorted, ascending) of codes to leave out, the
 * player's own. A game listed twice (several records) shows a code once. */
typedef struct bb_cheatlist bb_cheatlist;
/* Takes the open db on success (bb_cheatlist_close closes it); NULL: damaged, or out of memory (the caller still owns
 * db). index false: no row cache and no duplicate check, only bb_cheatlist_each works. */
bb_cheatlist *bb_cheatlist_open(bb_cheatdb *db, const uint32_t *records, unsigned n, const uint64_t *hide, unsigned nhide,
 bool index);
void bb_cheatlist_close(bb_cheatlist *list);
unsigned bb_cheatlist_count(const bb_cheatlist *list);
/* Row i's description (valid until 16 other rows have been asked for) and its type letter; NULL: damaged. */
const char *bb_cheatlist_row(bb_cheatlist *list, unsigned i, char *type);
/* Row i's code, and its description, in memory the caller frees; NULL: damaged or out of memory. */
char *bb_cheatlist_code(bb_cheatlist *list, unsigned i, char **desc);
/* Every row in order with its number (a list opened with index false: every entry of every game, no duplicate check,
 * numbered from 0): visit returns false to stop. Streams the blocks one at a time. false: damaged. */
typedef bool (*bb_cheatlist_visit)(void *user, unsigned row, uint64_t hash, const char *desc, const char *code, char type);
bool bb_cheatlist_each(bb_cheatlist *list, bb_cheatlist_visit visit, void *user);

/* Types in the packed lines: p PlayStation, c GBA CodeBreaker, g Game Boy GameShark, n Game Genie. Only codes the
 * core runs are packed. */
/* What the code is, as a short heading. type 0: a code from the player's file. */
const char *bb_cheatdb_type_note(char type);
/* A name that starts like the row above (prev): it from two words before the first difference, so rows that differ in the middle
 * ("... Level 10 ...", "... Level 20 ...") read differently on the list; name itself when nothing is shared or it would not shorten. */
const char *bb_cheat_fold(const char *name, const char *prev);
/* One line of a player's file, whole: *buf grows to hold it (up to max bytes). Returns its length with the newline,
 * -1 at the end, -2 when out of memory; a line longer than max is skipped to its end and reported as max + 1
 * (callers refuse it), never split. */
long bb_read_line(FILE *f, char **buf, size_t *room, size_t max);
#endif
