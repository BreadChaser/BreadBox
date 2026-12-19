#define _POSIX_C_SOURCE 200809L
#include "app_policy.h"
#include "bb_cheats.h"
#include "bb_cheatdb.h"
#ifdef BB_CHEAT_FILE_VIEW
#include "bb_cheat_file.h"
#endif
#include "cold_code.h"
BB_MENU_OBJECT;
#include "safefile.h"
#include "bb_paths.h"
#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef BB_USE_RESIDENT_MODULE
#include "resident_module.h"
_Static_assert(sizeof(bb_cheats) == sizeof(bb_cheats_raw), "bb_cheats layout size");
_Static_assert(offsetof(bb_cheats, list) == offsetof(bb_cheats_raw, list), "bb_cheats list");
_Static_assert(offsetof(bb_cheats, set) == offsetof(bb_cheats_raw, set), "bb_cheats set");

static inline const bb_cheats_api *chl_api(void)
{
 const bb_resident_exports *e = bb_resident_exports_get();
 return e ? e->cheats : NULL;
}
BB_MENU_CODE void bb_cheats_open_with(bb_cheats *c, const char *sys, const char *key, void (*reset)(void), void (*set)(unsigned, bool, const char *), const char *db_path, const uint8_t *db_key, unsigned max_active, bool (*valid)(const char *))
{ const bb_cheats_api *a = chl_api(); if (a) a->open_with((bb_cheats_raw *)c, sys, key, reset, set, db_path, db_key, max_active, valid); }
BB_MENU_CODE void bb_cheats_open(bb_cheats *c, const char *sys, const char *key, void (*reset)(void), void (*set)(unsigned, bool, const char *), const char *db_path, const uint8_t *db_key, unsigned max_active)
{ const bb_cheats_api *a = chl_api(); if (a) a->open((bb_cheats_raw *)c, sys, key, reset, set, db_path, db_key, max_active); }
BB_MENU_CODE void bb_cheats_open_checked(bb_cheats *c, const char *sys, const char *key, void (*reset)(void), void (*set)(unsigned, bool, const char *), bool (*valid)(const char *))
{ const bb_cheats_api *a = chl_api(); if (a) a->open_checked((bb_cheats_raw *)c, sys, key, reset, set, valid); }
BB_MENU_CODE void bb_cheats_close(bb_cheats *c) { const bb_cheats_api *a = chl_api(); if (a) a->close((bb_cheats_raw *)c); }
BB_MENU_CODE void bb_cheats_enter(bb_cheats *c) { const bb_cheats_api *a = chl_api(); if (a) a->enter((bb_cheats_raw *)c); }
BB_MENU_CODE void bb_cheats_leave(bb_cheats *c) { const bb_cheats_api *a = chl_api(); if (a) a->leave((bb_cheats_raw *)c); }
BB_MENU_CODE unsigned bb_cheats_count(const bb_cheats *c) { const bb_cheats_api *a = chl_api(); return a ? a->count((const bb_cheats_raw *)c) : 0; }
BB_MENU_CODE const char *bb_cheats_label(bb_cheats *c, unsigned i) { const bb_cheats_api *a = chl_api(); return a ? a->label((bb_cheats_raw *)c, i) : ""; }
BB_MENU_CODE bool bb_cheats_enabled(const bb_cheats *c, unsigned i) { const bb_cheats_api *a = chl_api(); return a ? a->enabled((const bb_cheats_raw *)c, i) : false; }
BB_MENU_CODE int bb_cheats_nth_on(const bb_cheats *c, unsigned n) { const bb_cheats_api *a = chl_api(); return a ? a->nth_on((const bb_cheats_raw *)c, n) : -1; }
BB_MENU_CODE bool bb_cheats_toggle(bb_cheats *c, unsigned i) { const bb_cheats_api *a = chl_api(); return a ? a->toggle((bb_cheats_raw *)c, i) : false; }
BB_MENU_CODE void bb_cheats_force_off(bb_cheats *c, unsigned i) { const bb_cheats_api *a = chl_api(); if (a) a->force_off((bb_cheats_raw *)c, i); }
BB_MENU_CODE bool bb_cheats_add(bb_cheats *c, const char *name, const char *code) { const bb_cheats_api *a = chl_api(); return a ? a->add((bb_cheats_raw *)c, name, code) : false; }
BB_MENU_CODE void bb_cheats_apply(bb_cheats *c) { const bb_cheats_api *a = chl_api(); if (a) a->apply((bb_cheats_raw *)c); }
BB_MENU_CODE const char *bb_cheats_refusal(const bb_cheats *c) { const bb_cheats_api *a = chl_api(); return a ? a->refusal((const bb_cheats_raw *)c) : "Could not save cheats"; }
BB_MENU_CODE const char *bb_cheats_note(bb_cheats *c, unsigned i) { const bb_cheats_api *a = chl_api(); return a ? a->note((bb_cheats_raw *)c, i) : "Cheat"; }
#ifdef BB_CHEAT_FILE_VIEW
BB_MENU_CODE const char *bb_cheat_file_limit_message(void) { return "Too many cheats on at once. Turn one off first."; }
#endif
#if BB_PROGRESS_PATHS
BB_MENU_CODE void bb_cheats_open_game(bb_cheats *c,const bbp_game *game,void (*reset)(void),void (*set)(unsigned,bool,const char *),
 const char *db_path,const uint8_t *db_key,unsigned max_active,bool (*valid)(const char *))
{ const bb_cheats_api *a = chl_api(); if (a) a->open_game(c, game, reset, set, db_path, db_key, max_active, valid); }
BB_MENU_CODE void bb_cheats_open_slot(bb_cheats *c,const bbp_playthrough *slot,void (*reset)(void),void (*set)(unsigned,bool,const char *),
 const char *db_path,const uint8_t *db_key,unsigned max_active,bool (*valid)(const char *))
{ const bb_cheats_api *a = chl_api(); if (a) a->open_slot(c, slot, reset, set, db_path, db_key, max_active, valid); }
#endif
#ifdef BB_CHEAT_EXTENDED_KEY
BB_MENU_CODE void bb_cheats_open_attached(bb_cheats *c,const struct bbp_game *game,void (*reset)(void),
 void (*set)(unsigned,bool,const char *),const char *path,const uint8_t key[16],
 unsigned limit,bool (*valid)(const char *))
{
 const bb_cheats_api *a=chl_api();
 if(a)a->open_attached(c,game,reset,set,path,key,limit,valid);
}
#endif
#ifdef BB_CHEAT_FILE_VIEW
BB_MENU_CODE bool bb_cheat_file_open(bb_cheats *c,const char *system,const char *key) { const bb_cheats_api *a=chl_api(); return a && a->file_open((bb_cheats_raw *)c,system,key); }
BB_MENU_CODE int bb_cheat_file_rows(bb_cheats *c) { const bb_cheats_api *a=chl_api(); return a?a->file_rows((bb_cheats_raw *)c):-1; }
BB_MENU_CODE const char *bb_cheat_file_code(bb_cheats *c,unsigned row,size_t *size,bool *enabled) { const bb_cheats_api *a=chl_api(); return a?a->file_code((bb_cheats_raw *)c,row,size,enabled):NULL; }
BB_MENU_CODE bool bb_cheat_file_enable(bb_cheats *c,unsigned row,bool enabled) { const bb_cheats_api *a=chl_api(); return a&&a->file_enable((bb_cheats_raw *)c,row,enabled); }
#endif
#else
#include "../../modules/resident/bb_cheats.c"
#endif
