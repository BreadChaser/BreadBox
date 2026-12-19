#pragma once
#include "backup_sheet.h"
#include "postcards.h"
#include "postcard_palette.h"
#include "page_turn.h"
#include "menu_overlay.h"
#include "ui_pause.h"
#include <stdio.h>

enum { BACKUP_ABI=2, BACKUP_TAG=5 };
typedef struct {
 backup_reader reader;
 void *(*allocate)(size_t);
 FILE *(*open)(const char *,const char *);
 size_t (*read)(void *,size_t,size_t,FILE *);
 int (*close)(FILE *);
 int (*seek)(FILE *,long,int);
 int (*get_byte)(FILE *);
 int (*read_error)(FILE *);
 int (*format)(char *,size_t,const char *,...);
 __typeof__(history_age_text) *age;
 __typeof__(history_ring_tag) *tag;
 __typeof__(history_card_kind) *kind;
 __typeof__(history_ring_why) *why;
 __typeof__(pc_open) *init;
 __typeof__(pc_close) *finish;
 __typeof__(pc_picture) *picture;
 __typeof__(pc_card_clear) *clear;
 __typeof__(pc_bar_keys) *keys;
 float (*baseline)(int);
 __typeof__(ui_text_ex) *text;
 __typeof__(ui_fit) *fit;
 __typeof__(ui_rect) *rect;
 bool (*navigate)(page_route);
 __typeof__(ui_swap_keys) *swap;
 bool (*poll)(u32 *,u32 *);
 void (*touch)(touchPosition *);
 void (*present)(pc_view *,void (*)(void *));
 int (*paper)(pc_view *,pc_palette *);
} backup_io;
_Static_assert(sizeof(backup_io)==31*sizeof(void *),"backup imports");
void backup_present(pc_view *,void (*)(void *));
int backup_paper(pc_view *,pc_palette *);
