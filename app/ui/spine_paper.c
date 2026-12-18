/* Resident trampolines for spine paper color calculation (implementation lives in
 * modules/resident/spine_paper.c on 3DS and is included directly for host tests).
 * Menu thread only (shelf_scene_spines.c). GPL-2.0-or-later. */
#include "spine_paper.h"
#include "cold_code.h"
BB_MENU_OBJECT;   /* the whole file lives in the layout gaps */

#ifdef BB_USE_RESIDENT_MODULE
#include "resident_module.h"

BB_MENU_CODE uint32_t spine_paper(int family, int region, const char *release, uint32_t cover_edge)
{
    const bb_resident_exports *e = bb_resident_exports_get();
    return (e && e->spine_paper) ? e->spine_paper->paper(family, region, release, cover_edge) : SPINE_PAPER_INLAY;
}

BB_MENU_CODE uint32_t spine_edge_stock(const uint16_t *tiled, int stride, int width, int height)
{
    const bb_resident_exports *e = bb_resident_exports_get();
    return (e && e->spine_paper) ? e->spine_paper->edge_stock(tiled, stride, width, height) : 0u;
}
#else
#include "../../modules/resident/spine_paper.c"
#endif
