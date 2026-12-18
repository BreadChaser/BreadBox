#pragma once
#include <stdbool.h>
/* The player-facing description texts: one key=text table in RomFS (assets/romfs/text/en.txt; another language is
 * another file there), read when a page that shows them opens and looked up by key. A row's text is its key
 * ("gba.screen_size"); a value's own text is the key plus the value's lowercase name ("gba.screen_size.fit").
 * A missing key gives NULL, never a crash: the caller falls back to the row's general text, or shows none. */
bool bb_text_open(void);                       /* counted: every open pairs with a bb_text_close */
void bb_text_close(void);
const char *bb_text(const char *key);          /* NULL: no such text (or the table is not open) */
const char *bb_text_value(const char *key,const char *value);   /* the text of key.<value>, NULL when the row has none */
const char *bb_text_each(const char *key,int *cursor);          /* every text under key.* in turn (cursor starts at 0); NULL at the end */
/* The cost of a value, measured speed loss: 0 none, 1 minor, 2 major. Entries next to the value's line:
 *   key.<value>.cost=minor|major   (both consoles), .cost_old / .cost_new for one console only
 *   key.<value>.cost_text=...      the note's words (a major one says what the cost is); else cost.minor / cost.major
 * Only measured costs are entered (docs/dev notes cite the source). *text gets the note's words, NULL for none. */
int bb_text_cost(const char *key,const char *value,bool new3ds,const char **text);
bool bb_text_cost_any(const char *key,bool new3ds);   /* some value of key costs on this console: the page reserves the note line */
