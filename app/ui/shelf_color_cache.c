/* Shelf box color cache is resident. The app supplies linear memory, index worker, and registry hooks. */
#include "shelf_color_cache.h"

#ifdef BB_USE_RESIDENT_MODULE
#include "bb_index.h"
#include "bb_registry.h"
#include "cold_code.h"
#include "resident_module.h"
#include "shelf_color_cache_io.h"
#include <3ds.h>
#include <stddef.h>

_Static_assert(sizeof(bb_shelf_box_color) == sizeof(box_color), "bb_shelf_box_color size");
_Static_assert(offsetof(bb_shelf_box_color, key) == offsetof(box_color, key), "bb_shelf_box_color key");
_Static_assert(offsetof(bb_shelf_box_color, old) == offsetof(box_color, old), "bb_shelf_box_color old");

BB_MENU_OBJECT_TEXT_CONST;

static const bb_shelf_color_cache_api *scc_mod;

static unsigned scc_io_sys_count(void) { return bb_system_count; }
static const void *scc_io_sys_at(unsigned i) { return bb_systems[i]; }
static const char *scc_io_sys_id(const void *s) { return ((const bb_system_t *)s)->id; }
static void scc_io_box_info(const void *boxes, int i, bb_shelf_box_info *out)
{
 const bb_library_game *b = &((const bb_library_game *)boxes)[i];
 *out = (bb_shelf_box_info){ b->system, b->key, b->color, b->accent, b->nocover, b->logo };
}

static const bb_shelf_color_cache_io io = {
 .linear_alloc = linearAlloc,
 .linear_free = linearFree,
 .index_cancelled = bb_index_cancelled,
 .index_defer_low = bb_index_defer_low,
 .system_count = scc_io_sys_count,
 .system_at = scc_io_sys_at,
 .system_id = scc_io_sys_id,
 .box_info = scc_io_box_info,
};

void bb_shelf_color_cache_bind(void)
{
 scc_mod = bb_resident_exports_get()->shelf_color_cache;
 scc_mod->bind(&io);
}

bool shelf_box_color_entry(const bb_library_game *b, box_color *out)
{
 bb_shelf_box_info info = { b->system, b->key, b->color, b->accent, b->nocover, b->logo };
 return scc_mod->box_color_entry(&info, (bb_shelf_box_color *)out);
}
bool shelf_color_cache_capture(const bb_library_game *boxes, int n) { return scc_mod->capture(boxes, n); }
void shelf_kept_colors_seat(void) { scc_mod->seat(); }
bool shelf_color_cache_take(box_color **out, int *count) { return scc_mod->take((bb_shelf_box_color **)out, count); }
box_color *shelf_color_cache_read(int *count) { return (box_color *)scc_mod->read(count); }
bool shelf_color_cache_queue(const box_color *colors, int count, bool settled)
{
 return scc_mod->queue((const bb_shelf_box_color *)colors, count, settled);
}

#else
#include "../../modules/resident/shelf_color_cache.c"
#endif
