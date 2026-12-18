#pragma once
#include "backup_sheet.h"
#include "menu_overlay.h"
#include "safefile.h"

enum { RESTORE_ABI=1, RESTORE_TAG=6 };
typedef struct {
 const backup_request *request;
 const hist_entry_t *choice;
 const char *battery;
 void *ram;
 struct restore_guard *guard;
 size_t size;
 bool game,committed;
} restore_job;

typedef struct {
 backup_reader reader;
 void *(*allocate)(size_t);
 __typeof__(history_list) *list;
 __typeof__(history_keep_current) *keep;
 __typeof__(history_adopt_copies) *archive;
 bool (*aside)(hist_kind_t);
 __typeof__(history_age_text) *age;
 __typeof__(history_card_kind) *kind;
 __typeof__(cards_copy_saves) *saves;
 int (*format)(char *,size_t,const char *,...);
 int (*ask)(const char *,const char *,const char *const *,int,int);
 bool (*flush)(void);
 __typeof__(safe_read_exact) *read;
 __typeof__(safe_verify) *verify;
 __typeof__(safe_restore) *restore;
 bool (*seal)(const char *,const void *,size_t,const void *,size_t);
} restore_io;
bool bb_save_retire_continue(hist_kind_t kind);
unsigned restore_entry(const bb_overlay_imports *,void *);
bool backup_run(restore_job *,void (*notice)(const char *));
