/* Synchronous drawing ports. The caller owns the UI and progress state. */
#pragma once
#include "bb_setup_view.h"
#include "bb_index.h"
#include "bb_datapack.h"
#include "bb_setup.h"
#include "cover_progress.h"
typedef struct {
 int (*snprintf)(char *, size_t, const char *, ...);
 bb_index_status_t (*bb_index_scan_progress)(char *, size_t, unsigned *, bool *);
 int (*bb_system_total)(void);
 uint64_t (*time_ms)(void);
 void (*bb_setup_read_saves)(bb_setup_save_progress *);
 bool (*covers_transfers)(bb_art_transfer *);
 bool (*covers_collection_progress)(bb_cover_totals *);
 bool (*covers_spine_progress)(bb_cover_totals *);
 void (*text)(float, float, float, uint32_t, bool, const char *);
 float (*text_width)(float, const char *);
 const char * (*ui_fit)(const char *, float, float);
 uint32_t (*ink)(bool room);
 float (*paper_top)(float baseline, float size);
 bool (*theme_is_room)(void);
 dp_check_state (*datapack_check_status)(void);
 void (*ui_room_card_art)(const char *, void (*)(void *), void *);
 void (*ui_menu_backdrop)(void);
 void (*ui_menu_header)(const char *, const char *);
 void (*ui_bar_draw)(const ui_button_t *, int);
 /* Optional (NULL: the notebook sheet above): the rows as words (label, value or "") on the bar card; back NULL while Setup holds. */
 void (*rows_card)(const char *title, const char *const *labels, const char *const *values, unsigned n, const ui_button_t *back);
} bb_setup_view_io;
