/* Reader for the bundled cheat lists (include/breadbox/bb_cheatdb.h). Cold menu code: never in a frame. */
#include "bb_cheatdb.h"
#include "cold_code.h"
BB_MENU_OBJECT;   /* all menu code: its strings and tables go to the linker gaps */
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#ifdef BB_USE_RESIDENT_MODULE
#include "resident_module.h"
_Static_assert(sizeof(bb_cheatdb) == sizeof(bb_cheatdb_raw), "bb_cheatdb layout size");
_Static_assert(offsetof(bb_cheatdb, key_len) == offsetof(bb_cheatdb_raw, key_len), "bb_cheatdb key_len");
_Static_assert(offsetof(bb_cheatdb, source) == offsetof(bb_cheatdb_raw, source), "bb_cheatdb source");

static inline const bb_cheatdb_api *cdb_api(void)
{
 const bb_resident_exports *e = bb_resident_exports_get();
 return e ? e->cheatdb : NULL;
}
BB_MENU_CODE uint64_t bb_cheat_hash(const char *code) { const bb_cheatdb_api *a = cdb_api(); return a ? a->hash(code) : 0; }
BB_MENU_CODE bool bb_cheatdb_open(bb_cheatdb *db, const char *path) { const bb_cheatdb_api *a = cdb_api(); return a ? a->open((bb_cheatdb_raw *)db, path) : false; }
BB_MENU_CODE void bb_cheatdb_set_packs(unsigned current, unsigned previous) { const bb_cheatdb_api *a = cdb_api(); if (a) a->set_packs(current, previous); }
BB_MENU_CODE bool bb_cheatdb_open_next(bb_cheatdb *db, const char *builtin_path, unsigned *next) { const bb_cheatdb_api *a = cdb_api(); return a ? a->open_next((bb_cheatdb_raw *)db, builtin_path, next) : false; }
BB_MENU_CODE bool bb_cheatdb_open_list(bb_cheatdb *db, const char *builtin_path) { const bb_cheatdb_api *a = cdb_api(); return a ? a->open_list((bb_cheatdb_raw *)db, builtin_path) : false; }
BB_MENU_CODE void bb_cheatdb_close(bb_cheatdb *db) { const bb_cheatdb_api *a = cdb_api(); if (a) a->close((bb_cheatdb_raw *)db); }
BB_MENU_CODE bool bb_cheatdb_record(bb_cheatdb *db, uint32_t i, uint8_t *key) { const bb_cheatdb_api *a = cdb_api(); return a ? a->record((bb_cheatdb_raw *)db, i, key) : false; }
BB_MENU_CODE bool bb_cheatdb_entries(bb_cheatdb *db, uint32_t i, uint32_t *entries) { const bb_cheatdb_api *a = cdb_api(); return a ? a->entries((bb_cheatdb_raw *)db, i, entries) : false; }
BB_MENU_CODE int bb_cheatdb_find_checked(bb_cheatdb *db, const uint8_t key[4], uint32_t *record) { const bb_cheatdb_api *a = cdb_api(); return a ? a->find_checked((bb_cheatdb_raw *)db, key, record) : -1; }
BB_MENU_CODE bool bb_cheatdb_find(bb_cheatdb *db, const uint8_t key[4], uint32_t *record) { const bb_cheatdb_api *a = cdb_api(); return a ? a->find((bb_cheatdb_raw *)db, key, record) : false; }
BB_MENU_CODE bb_cheatlist *bb_cheatlist_open(bb_cheatdb *db, const uint32_t *records, unsigned n, const uint64_t *hide, unsigned nhide, bool index) { const bb_cheatdb_api *a = cdb_api(); return a ? a->list_open((bb_cheatdb_raw *)db, records, n, hide, nhide, index) : NULL; }
BB_MENU_CODE void bb_cheatlist_close(bb_cheatlist *l) { const bb_cheatdb_api *a = cdb_api(); if (a) a->list_close(l); }
BB_MENU_CODE unsigned bb_cheatlist_count(const bb_cheatlist *l) { const bb_cheatdb_api *a = cdb_api(); return a ? a->list_count(l) : 0; }
BB_MENU_CODE const char *bb_cheatlist_row(bb_cheatlist *l, unsigned i, char *type) { const bb_cheatdb_api *a = cdb_api(); return a ? a->list_row(l, i, type) : NULL; }
BB_MENU_CODE char *bb_cheatlist_code(bb_cheatlist *l, unsigned i, char **desc) { const bb_cheatdb_api *a = cdb_api(); return a ? a->list_code(l, i, desc) : NULL; }
BB_MENU_CODE bool bb_cheatlist_each(bb_cheatlist *l, bb_cheatlist_visit visit, void *user) { const bb_cheatdb_api *a = cdb_api(); return a ? a->list_each(l, visit, user) : false; }
BB_MENU_CODE const char *bb_cheatdb_type_note(char type) { const bb_cheatdb_api *a = cdb_api(); return a ? a->type_note(type) : "Cheat"; }
BB_MENU_CODE const char *bb_cheat_fold(const char *name, const char *prev) { const bb_cheatdb_api *a = cdb_api(); return a ? a->fold(name, prev) : name; }
BB_MENU_CODE enum bb_cheatdb_check bb_cheatdb_verify(const char *path, const char *types, unsigned key_len,
 bb_cheatdb_cursor *cursor, bool (*yield)(void))
{ const bb_cheatdb_api *a = cdb_api(); return a ? a->verify(path, types, key_len, cursor, yield) : BB_CHEATDB_IO; }
#else
#include "../../modules/resident/bb_cheatdb.c"
#endif

BB_MENU_CODE long bb_read_line(FILE *f, char **buf, size_t *room, size_t max)
{
 size_t n = 0;
 for (;;) {
  if (*room - n < 2) {
   size_t cap = *room ? *room * 2 : 256;
   if (cap > max + 2) cap = max + 2;
   char *grown = cap > *room ? realloc(*buf, cap) : NULL;
   if (!grown) {
    int ch;
    while ((ch = fgetc(f)) != EOF && ch != '\n') {}
    return *room >= max ? (long)max + 1 : -2;
   }
   *buf = grown; *room = cap;
  }
  if (!fgets(*buf + n, (int)(*room - n), f)) {
   if (ferror(f)) return -2;
   break;
  }
  n += strlen(*buf + n);
  if (n && (*buf)[n - 1] == '\n') return (long)n;
 }
 return n ? (long)n : -1;
}
