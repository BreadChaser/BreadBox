#pragma once
#include "library_model.h"

#define SHELF_CACHE_MAX 1024

typedef struct {
 const bb_system_t *system;
 uint64_t key;
 uint32_t color, accent;
 bool nocover, logo, old;
} box_color;

bool shelf_box_color_entry(const bb_library_game *box, box_color *out);
bool shelf_color_cache_capture(const bb_library_game *boxes, int n);
bool shelf_color_cache_take(box_color **out, int *count);   // take the snapshot, including an empty one
box_color *shelf_color_cache_read(int *count);   // index worker fallback; only portable colour records are saved
bool shelf_color_cache_queue(const box_color *colors, int count, bool settled);
