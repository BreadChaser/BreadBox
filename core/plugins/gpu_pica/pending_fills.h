/* Part of gpu_pica.c (included there, one translation unit): VRAM fills
 * the renderer drew on the GPU and writes to software VRAM only when the CPU
 * needs that VRAM. */
#ifndef GPU_PICA_PENDING_FILLS_H
#define GPU_PICA_PENDING_FILLS_H

// ------------------------------------------------------------------ deferred fills

typedef struct { s16 x, y, w, h; u16 col; } pfill;
static pfill fills[32];
static int nfills;

static void apply_fill_reference(const pfill *f)
{
	for (int r = 0; r < f->h; r++) {
		u16 *row = gpu.vram + ((f->y + r) & 511) * VRAM_W;
		for (int k = 0; k < f->w; k++)
			row[(f->x + k) & 1023] = f->col;
	}
}

static void apply_fill(const pfill *f)
{
	// gldbg=131072: baseline renderer CPU paths.
	if (pica_debug & PICA_DEBUG_REFERENCE_CACHE) { apply_fill_reference(f); return; }
	// GP0 fills start and end on 16-pixel boundaries. Split horizontal
	// wrapping once, then fill pairs without a wrap test for every pixel.
	int first = f->w < VRAM_W - f->x ? f->w : VRAM_W - f->x;
	u32 col = f->col | ((u32)f->col << 16);
	for (int r = 0; r < f->h; r++) {
		u32a *row = (u32a *)(gpu.vram + ((f->y + r) & 511) * VRAM_W);
		for (int k = 0; k < first / 2; k++)
			row[f->x / 2 + k] = col;
		for (int k = 0; k < (f->w - first) / 2; k++)
			row[k] = col;
	}
}

static void defer_fill(int x, int y, int w, int h, u16 col)
{
	for (int i = 0; i < nfills; i++)   // the same area again: the old fill no longer matters
		if (fills[i].x == x && fills[i].y == y && fills[i].w == w && fills[i].h == h) {
			fills[i].col = col;
			if (i != nfills - 1) {   // keep the order: it is the newest now
				pfill f = fills[i];
				memmove(&fills[i], &fills[i + 1], (nfills - 1 - i) * sizeof(pfill));
				fills[nfills - 1] = f;
			}
			return;
		}
	if (nfills == 32) {
		apply_fill(&fills[0]);
		memmove(&fills[0], &fills[1], 31 * sizeof(pfill));
		nfills--;
	}
	fills[nfills++] = (pfill){ x, y, w, h, col };
}

// write the pending fills that touch this VRAM rectangle (in order); fills
// never wrap (fill_rect splits them), so a linear test finds them
static void settle_fills(int x, int y, int w, int h)
{
	int keep = 0;
	for (int i = 0; i < nfills; i++) {
		const pfill *f = &fills[i];
		bool hit = !(f->x >= x + w || f->x + f->w <= x || f->y >= y + h || f->y + f->h <= y);
		if (hit)
			apply_fill(f);
		else
			fills[keep++] = *f;
	}
	nfills = keep;
}

#endif
