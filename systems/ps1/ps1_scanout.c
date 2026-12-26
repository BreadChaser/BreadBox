/* video.o submits one unrotated PS1 scanout through this adapter. The PICA
 * sampler clamps to the backing texture, not the game's rectangle in it. */
#include "app_config.h"
#include "platform_video.h"
#include "cold_code.h"

typedef struct { float pos[4], uv[4]; } scan_axis;

static inline int bounds(scan_axis *a, float origin, float length, int source,
                         float start, float end, float samples)
{
	a->pos[0] = origin;
	a->uv[0] = start;
	/* At 1:1 or when shrinking, aligned pixel centres are already safe. */
	if (source >= length*samples && origin*samples == (int)(origin*samples) &&
	    length*samples == (int)(length*samples)) {
		a->pos[1] = origin + length;
		a->uv[1] = end;
		return 1;
	}
	float half = .5f / source;
	a->pos[1] = origin + length*half;
	a->pos[2] = origin + length - length*half;
	a->pos[3] = origin + length;
	a->uv[0] = a->uv[1] = start + (end-start)*half;
	a->uv[2] = a->uv[3] = end - (end-start)*half;
	return 3;
}

typedef bool (*submit_image)(C2D_Image, const C2D_DrawParams *, const C2D_ImageTint *);

/* Split only on magnified axes. The caller supplies the batch submission
 * function so this geometry has no renderer state of its own. */
static inline bool draw_clamped(C2D_Image image, const C2D_DrawParams *params,
                                const C2D_ImageTint *tint, float samples, submit_image submit)
{
	if (!samples) return submit(image, params, tint);
	const Tex3DS_SubTexture *src = image.subtex;
	scan_axis x, y;
	int nx = bounds(&x, params->pos.x, params->pos.w, src->width, src->left, src->right, samples);
	int ny = bounds(&y, params->pos.y, params->pos.h, src->height, src->top, src->bottom, samples);
	if (nx == 1 && ny == 1) return submit(image, params, tint);

	/* Keep the interior mapping. Only the outer half-texels repeat their
	 * edge colour, including at corners. All pieces share one texture. */
	Tex3DS_SubTexture tile = *src;
	C2D_DrawParams p = *params;
	image.subtex = &tile;
	for (int j = 0; j < ny; j++) {
		p.pos.y = y.pos[j];
		p.pos.h = y.pos[j+1] - p.pos.y;
		tile.top = y.uv[j];
		tile.bottom = y.uv[j+1];
		for (int i = 0; i < nx; i++) {
			p.pos.x = x.pos[i];
			p.pos.w = x.pos[i+1] - p.pos.x;
			tile.left = x.uv[i];
			tile.right = x.uv[i+1];
			if (p.pos.w > 0 && p.pos.h > 0 && !submit(image, &p, tint)) return false;
		}
	}
	return true;
}

/* Place the adapter at the end of the frontend cold window so the
 * existing frame functions and the disc reader keep their addresses. */
BB_FRONTEND_COLD bool ps1_draw_scanout(C2D_Image image, const C2D_DrawParams *params, const C2D_ImageTint *tint)
{
	float samples = 0;
	if (g_cfg.smooth) samples = video_top_aa() && !video_top_plain() ? 2 : 1;
	return draw_clamped(image, params, tint, samples, C2D_DrawImage);
}
