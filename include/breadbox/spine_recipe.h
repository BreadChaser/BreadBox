/* Shared by the cover lane and the private spine editor. */
#ifndef BB_SPINE_RECIPE_H
#define BB_SPINE_RECIPE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { BB_SPINE_WIDTH = 32, BB_SPINE_LENGTH = 112, BB_SPINE_RECIPE_ART = 255 };
#define BB_NES_SPINE_RECIPES "romfs:/spines/nes.bbs"
enum { BB_SPINE_RECTANGLE, BB_SPINE_WARM_INK, BB_SPINE_RED_INK };
typedef struct {
	uint16_t x, y, w, h;
} bb_spine_rect;
typedef struct {
	bb_spine_rect source, target;
	int16_t angle;     /* clockwise, in whole degrees */
	int8_t stretch;    /* percent along the rotated artwork's destination y axis */
	uint8_t mask;
} bb_spine_cut;
typedef struct {
	uint32_t fingerprint;
	uint8_t count;
	bb_spine_cut cut[2];
} bb_spine_recipe;

typedef int (*bb_spine_scan)(const char *input, const char *format, ...);

bool bb_spine_parse_fields(const char *fields, bb_spine_recipe *out, bb_spine_scan scan);
uint32_t bb_spine_carton_stock(const char *title, uint32_t accent);
typedef struct {
	float uv_bottom, top, width, length;
} bb_spine_oval_layout;
/* Computes the sampled oval and its destination without touching GPU state. */
bool bb_spine_oval(const uint32_t *pixels, int stride, int height, float u, float v,
                  float y, float w, float h, bb_spine_oval_layout *layout);
bool bb_spine_recipe_read(const char *filename, const char *key, bb_spine_recipe *out);
bool bb_spine_user_path(char *out, size_t cap, const char *rom_path, bool nested);
uint32_t bb_spine_cover_fingerprint(const uint32_t *pixels, int width, int height);
bool bb_spine_recipe_render(const bb_spine_recipe *recipe, const uint32_t *cover, int width, int height,
                            uint32_t panel[BB_SPINE_WIDTH * BB_SPINE_LENGTH]);
/* Returns the angle correction to add to the clockwise 90-degree placement. */
int bb_spine_straighten(const bb_spine_cut *cut, const uint32_t *cover, int width, int height);
#endif
