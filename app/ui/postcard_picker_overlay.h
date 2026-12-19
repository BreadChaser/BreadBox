#ifndef BB_POSTCARD_PICKER_OVERLAY_H
#define BB_POSTCARD_PICKER_OVERLAY_H

#include "bb_postcard_inventory.h"
#include "bb_paths.h"
#include "bb_gen.h"
#include "library_model.h"
#include "bb_slot_store.h"
#include "r15_screens.h"
#include "menu_overlay.h"
#include "page_turn.h"
#include "postcard_fill.h"
#include "postcards.h"
#include "safefile.h"
#include "history.h"

enum { BB_POSTCARD_PICKER_ABI=4, BB_POSTCARD_PICKER_TAG=4 };

typedef struct {
 const char *group,*path,*ext;
 hist_probe probe;
 hist_picker pick;
 hist_entry_t *out;
} bb_older_request;

typedef struct {
 const bb_library_game *game;
 const bb_postcard_inventory *inventory;
 bb_postcard_launch **requested;
 pc_view **deferred_close;
 const bb_older_request *older;
} bb_postcard_picker_args;

typedef struct {
 void *(*allocate)(size_t);
 void (*release)(void *);
 void *(*linear_allocate)(size_t);
 void (*linear_release)(void *);
 FILE *(*open)(const char *,const char *);
 size_t (*read)(void *,size_t,size_t,FILE *);
 int (*close)(FILE *);
 int (*seek)(FILE *,long,int);
 long (*tell)(FILE *);
 int (*format)(char *,size_t,const char *,...);
 safe_name_t (*candidates)(const char *,unsigned *);
 bool (*candidate_path)(char *,const char *,safe_source_t);
 int (*state_path)(char *,size_t,const char *,unsigned,const char *);
 uint32_t (*stamp)(const char *,uint32_t);
 __typeof__(pc_fill_start) *fill_start;
 __typeof__(pc_fill_done) *fill_done;
 __typeof__(pc_fill_wait) *fill_wait;
 __typeof__(pc_fill_guard) *fill_guard;
 __typeof__(pc_fill_unguard) *fill_unguard;
 __typeof__(pc_open) *board_open;
 __typeof__(pc_close) *board_close;
 __typeof__(pc_picture) *picture;
 __typeof__(pc_bar_build) *bar;
 __typeof__(pc_bar_keys) *bar_keys;
 __typeof__(pc_input) *input;
 bool (*poll)(u32 *);
 uint64_t (*clock)(void);
 bool (*navigate)(page_route);
 void (*present)(pc_view *,uint64_t elapsed_ticks);
 __typeof__(history_older) *older_list;
 __typeof__(history_keep_current) *keep;
 int (*get_byte)(FILE *);
 int (*read_error)(FILE *);
} bb_postcard_picker_imports;

_Static_assert(sizeof(bb_postcard_picker_imports)==33*sizeof(void *),"postcard picker imports");
#endif
