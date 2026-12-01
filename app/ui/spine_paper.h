#pragma once
/* The stock a spine is printed on (owner's pick A1): spine_paper.c. Colours are 0xRRGGBB. */
#include <stdint.h>
enum { SPINE_PAPER_GBA, SPINE_PAPER_GB, SPINE_PAPER_JEWEL };
enum { SPINE_REGION_US, SPINE_REGION_PAL, SPINE_REGION_JP };   /* as SHELF_REGION_* */
#define SPINE_PAPER_INLAY 0x1a1a1du   /* a jewel case's standard dark inlay (North America, Europe) */
#define SPINE_PAPER_IVORY 0xf3eddfu   /* a Game Boy Advance carton without a known front */
/* release: the cover's release name ("gba/Advance Wars (USA)"), NULL unknown; cover_edge: spine_edge_stock, 0 none. */
uint32_t spine_paper(int family, int region, const char *release, uint32_t cover_edge);
/* The colour of a cover's illustrated edges within the designer's limits, from its small copy (Morton-tiled RGB565,
 * `stride` texels wide, the picture width x height in its top left). 0: no usable front. */
uint32_t spine_edge_stock(const uint16_t *tiled, int stride, int width, int height);
