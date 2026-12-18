/* Typed sub-table for menu-only spine paper stock calculations (modules/resident/spine_paper.c). */
typedef struct {
 uint32_t (*paper)(int family, int region, const char *release, uint32_t cover_edge);
 uint32_t (*edge_stock)(const uint16_t *tiled, int stride, int width, int height);
} bb_spine_paper_api;
