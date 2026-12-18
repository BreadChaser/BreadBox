#pragma once
#include "bb_index.h"
#include "bb_registry.h"
#include "shelf.h"

// what the shelves were built from: the shared index and every system's published count
// (the PlayStation library is published after the index settles)
static inline unsigned library_key(void) { return bb_index_generation() * 2654435761u + (unsigned)bb_system_total(); }

void shelf_colors_remember(const shelf_box *boxes, int count);
void shelf_colors_apply(shelf_box *boxes, int count);
void shelf_colors_covers_changed(shelf_box *boxes, int count);
void shelf_colors_forget(shelf_view *view, shelf_box *boxes, int count);
void shelf_colors_prepare_capture(bool capture, bool settled);
void shelf_colors_keep(const shelf_view *view, shelf_box *boxes, int count, bool built, unsigned generation);
void shelf_colors_cancel_restore(void);
void shelf_colors_release(void);
bool shelf_colors_restore(const shelf_view *view, shelf_box *boxes, int count, bool built, unsigned generation);
bool shelf_colors_ready(bool built);
bool shelf_colors_catalog_matches(const shelf_view *view, const shelf_box *boxes, int count, unsigned generation);
void shelf_colors_queue_save(void);
