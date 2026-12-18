#include "covers_internal.h"
#include "spine_recipe.h"
#include "cold_code.h"

#ifdef BB_NES_STUDIO
BB_MENU_OBJECT;

/* Only the counted spine job uses this. Match the same user PNG locations as
 * the ordinary cover loader, then use the ordinary cover source if online. */
static u32 *recipe_cover(cover_lane *lane, const cover_record *r, bool cache_only, int *w, int *h)
{
	char path[PATH_LEN];
	struct stat st;
	if (bb_spine_user_path(path, sizeof(path), r->path, false)
	    && !stat(path, &st) && S_ISREG(st.st_mode)) return decode_png(NULL, 0, path, w, h);
	if (bb_spine_user_path(path, sizeof(path), r->path, true)
	    && !stat(path, &st) && S_ISREG(st.st_mode)) return decode_png(NULL, 0, path, w, h);
	covers_cache_path(r->key, ".png", path, sizeof(path));
	if (!stat(path, &st) && S_ISREG(st.st_mode)) return decode_png(NULL, 0, path, w, h);
	if (cache_only || covers_paused || covers_quit) return NULL;
	return covers_recipe_download(lane, r, w, h);
}
/* The regular cover job owns the path and transfer policy. This job builds a
 * transparent title panel into the same RGBA4 tile order as cached logos. */
static bool recipe_texture(const bb_spine_recipe *recipe, const u32 *cover, int w, int h, cover_t *out)
{
	u32 *panel = malloc(BB_SPINE_WIDTH * BB_SPINE_LENGTH * sizeof(*panel));
	if (!panel) return false;
	bool visible = bb_spine_recipe_render(recipe, cover, w, h, panel);
	const int stride = spine_logo_extent(BB_SPINE_LENGTH + 2);
	const size_t bytes = spine_logo_bytes(BB_SPINE_LENGTH, BB_SPINE_WIDTH);
	u16 *texture = visible ? calloc(1, bytes) : NULL;
	if (texture) {
		for (unsigned y = 0; y < BB_SPINE_LENGTH; y++)
			for (unsigned x = 0; x < BB_SPINE_WIDTH; x++) {
				u32 p = panel[y * BB_SPINE_WIDTH + x];
				unsigned u = y + 1, v = BB_SPINE_WIDTH - x;
				unsigned tile = (v & ~7u) * stride + (u & ~7u) * 8 +
				                (u & 1) + ((v & 1) << 1) + ((u & 2) << 1) + ((v & 2) << 2) +
				                ((u & 4) << 2) + ((v & 4) << 3);
				texture[tile] = ((p >> 16) & 0xf000) | ((p >> 12) & 0x0f00) |
				                ((p >> 8) & 0x00f0) | (((p & 255) + 8) / 17);
			}
		*out = (cover_t){ .data = (u8 *)texture, .w = BB_SPINE_LENGTH, .h = BB_SPINE_WIDTH,
		                  .publisher = BB_SPINE_RECIPE_ART };
	}
	free(panel);
	return texture != NULL;
}

bool covers_studio_spine_load(cover_lane *lane, const cover_record *r, bool cache_only, bool *retry, cover_t *out)
{
	if (strncmp(r->key, "nes/", 4)) return covers_spine_load(lane, r, cache_only, retry, out);
	bb_spine_recipe recipe;
	bool has_recipe = bb_spine_recipe_read(BB_NES_SPINE_RECIPES, r->key, &recipe);
	if (has_recipe) {
		int w, h;
		u32 *px = recipe_cover(lane, r, cache_only || sw_nonet, &w, &h);
		bool ok = px && recipe_texture(&recipe, px, w, h, out);
		free(px);
		if (ok) {
			*retry = false;
			log_printf("covers: spine recipe applied to %s\n", r->key);
			return true;
		}
	}
	bool ok = covers_spine_load(lane, r, cache_only, retry, out);
	if (ok) {
		/* A cached automatic title can be displayed while the recipe's front is downloaded. */
		if (has_recipe && cache_only && !sw_nonet) out->lowres = true;
	}
	return ok;
}
#endif
