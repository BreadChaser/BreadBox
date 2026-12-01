#ifndef PICA_ATLAS_VICTIM_H
#define PICA_ATLAS_VICTIM_H

#include <stdint.h>

enum { PICA_ATLAS_CELLS = 32 };

int ps1_atlas_search_2x2(const uint64_t priority[PICA_ATLAS_CELLS][PICA_ATLAS_CELLS]);
int ps1_atlas_search_2x2_u32(const uint32_t priority[PICA_ATLAS_CELLS][PICA_ATLAS_CELLS]);
void ps1_atlas_window_u32(uint32_t priority[PICA_ATLAS_CELLS][PICA_ATLAS_CELLS],
	int cw, int ch, int *bx, int *by);
void ps1_atlas_window_u64(uint64_t priority[PICA_ATLAS_CELLS][PICA_ATLAS_CELLS],
	int cw, int ch, int *bx, int *by);
void ps1_atlas_zero_free_u32(uint32_t m[PICA_ATLAS_CELLS][PICA_ATLAS_CELLS],
	const uint32_t cell_rows[PICA_ATLAS_CELLS]);
void ps1_atlas_fill_u64_rect(uint64_t m[PICA_ATLAS_CELLS][PICA_ATLAS_CELLS],
	int ox, int oy, int ocw, int och, uint64_t v);
void ps1_atlas_fill_u32_rect(uint32_t m[PICA_ATLAS_CELLS][PICA_ATLAS_CELLS],
	int ox, int oy, int ocw, int och, uint32_t v);

#ifndef PICA_ATLAS_VICTIM_INTERFACE_ONLY

#ifdef __ELF__
#define PICA_VICTIM_SECTION __attribute__((section(".pica_atlas_victim.text")))
#else
#define PICA_VICTIM_SECTION
#endif

#if (defined(__3DS__) && defined(PICA_LAYOUT_SPLIT)) || defined(PICA_SIM_ATLAS_SEARCH)

/* Preserve the core's call site and let the platform place its search. */
static __attribute__((__noinline__)) PICA_VICTIM_SECTION
int atlas_oldest_2x2(const uint64_t priority[PICA_ATLAS_CELLS][PICA_ATLAS_CELLS])
{
	return ps1_atlas_search_2x2(priority);
}

static inline int atlas_oldest_2x2_u32(const uint32_t priority[PICA_ATLAS_CELLS][PICA_ATLAS_CELLS])
{
	return ps1_atlas_search_2x2_u32(priority);
}

static inline void atlas_oldest_window_u32(uint32_t priority[PICA_ATLAS_CELLS][PICA_ATLAS_CELLS],
	int cw, int ch, int *bx, int *by)
{
	ps1_atlas_window_u32(priority, cw, ch, bx, by);
}

static inline void atlas_oldest_window(uint64_t priority[PICA_ATLAS_CELLS][PICA_ATLAS_CELLS],
	int cw, int ch, int *bx, int *by)
{
	ps1_atlas_window_u64(priority, cw, ch, bx, by);
}
#else
/* Select the first least-recently-used 2x2 window in row order. */
static __attribute__((__noinline__)) PICA_VICTIM_SECTION
int atlas_oldest_2x2(const uint64_t priority[PICA_ATLAS_CELLS][PICA_ATLAS_CELLS])
{
	uint64_t best = UINT64_MAX;
	int anchor = -1;
	for (int y = 0; y + 1 < PICA_ATLAS_CELLS; y++) {
		uint64_t left = priority[y][0] > priority[y + 1][0]
			? priority[y][0] : priority[y + 1][0];
		for (int x = 1; x < PICA_ATLAS_CELLS; x++) {
			uint64_t top = priority[y][x], bottom = priority[y + 1][x];
			uint64_t right = top > bottom ? top : bottom;
			uint64_t newest = left > right ? left : right;
			if (newest < best) {
				best = newest;
				anchor = (y << 16) | (x - 1);
			}
			left = right;
		}
	}
	return anchor;
}

static inline int atlas_oldest_2x2_u32(const uint32_t priority[PICA_ATLAS_CELLS][PICA_ATLAS_CELLS])
{
	uint32_t best = UINT32_MAX;
	int anchor = -1;
	for (int y = 0; y + 1 < PICA_ATLAS_CELLS; y++) {
		const uint32_t *top = priority[y];
		const uint32_t *bot = priority[y + 1];
		uint32_t left = top[0] > bot[0] ? top[0] : bot[0];
		for (int x = 1; x < PICA_ATLAS_CELLS; x++) {
			uint32_t t = top[x];
			if (t >= best) {
				left = t;
				continue;
			}
			uint32_t b = bot[x];
			uint32_t right = t > b ? t : b;
			uint32_t newest = left > right ? left : right;
			if (newest < best) {
				best = newest;
				anchor = (y << 16) | (x - 1);
				if (!best)
					return anchor;
			}
			left = right;
		}
	}
	return anchor;
}

static inline void atlas_oldest_window(uint64_t priority[PICA_ATLAS_CELLS][PICA_ATLAS_CELLS],
	int cw, int ch, int *bx, int *by)
{
	int p = 1;
	for (; 2 * p <= cw; p *= 2)
		for (int y = 0; y < PICA_ATLAS_CELLS; y++)
			for (int x = 0; x + 2 * p <= PICA_ATLAS_CELLS; x++)
				if (priority[y][x + p] > priority[y][x]) priority[y][x] = priority[y][x + p];
	if (p < cw)
		for (int y = 0; y < PICA_ATLAS_CELLS; y++)
			for (int x = 0; x + cw <= PICA_ATLAS_CELLS; x++)
				if (priority[y][x + cw - p] > priority[y][x]) priority[y][x] = priority[y][x + cw - p];
	for (p = 1; 2 * p <= ch; p *= 2)
		for (int y = 0; y + 2 * p <= PICA_ATLAS_CELLS; y++)
			for (int x = 0; x + cw <= PICA_ATLAS_CELLS; x++)
				if (priority[y + p][x] > priority[y][x]) priority[y][x] = priority[y + p][x];
	if (p < ch)
		for (int y = 0; y + ch <= PICA_ATLAS_CELLS; y++)
			for (int x = 0; x + cw <= PICA_ATLAS_CELLS; x++)
				if (priority[y + ch - p][x] > priority[y][x]) priority[y][x] = priority[y + ch - p][x];
	uint64_t best = UINT64_MAX;
	for (int y = 0; y + ch <= PICA_ATLAS_CELLS; y++)
		for (int x = 0; x + cw <= PICA_ATLAS_CELLS; x++)
			if (priority[y][x] < best) { best = priority[y][x]; *bx = x; *by = y; }
}

static inline void atlas_oldest_window_u32(uint32_t priority[PICA_ATLAS_CELLS][PICA_ATLAS_CELLS],
	int cw, int ch, int *bx, int *by)
{
	int p = 1;
	for (; 2 * p <= cw; p *= 2)
		for (int y = 0; y < PICA_ATLAS_CELLS; y++) {
			uint32_t *row = priority[y];
			for (int x = 0; x + 2 * p <= PICA_ATLAS_CELLS; x++)
				if (row[x + p] > row[x]) row[x] = row[x + p];
		}
	if (p < cw)
		for (int y = 0; y < PICA_ATLAS_CELLS; y++) {
			uint32_t *row = priority[y];
			for (int x = 0; x + cw <= PICA_ATLAS_CELLS; x++)
				if (row[x + cw - p] > row[x]) row[x] = row[x + cw - p];
		}
	for (p = 1; 2 * p <= ch; p *= 2)
		for (int y = 0; y + 2 * p <= PICA_ATLAS_CELLS; y++) {
			uint32_t *r0 = priority[y], *r1 = priority[y + p];
			for (int x = 0; x + cw <= PICA_ATLAS_CELLS; x++)
				if (r1[x] > r0[x]) r0[x] = r1[x];
		}
	if (p < ch)
		for (int y = 0; y + ch <= PICA_ATLAS_CELLS; y++) {
			uint32_t *r0 = priority[y], *r1 = priority[y + ch - p];
			for (int x = 0; x + cw <= PICA_ATLAS_CELLS; x++)
				if (r1[x] > r0[x]) r0[x] = r1[x];
		}
	uint32_t best = UINT32_MAX;
	for (int y = 0; y + ch <= PICA_ATLAS_CELLS; y++) {
		const uint32_t *row = priority[y];
		for (int x = 0; x + cw <= PICA_ATLAS_CELLS; x++)
			if (row[x] < best) {
				best = row[x];
				*bx = x;
				*by = y;
				if (!best)
					return;
			}
	}
}
#endif

#undef PICA_VICTIM_SECTION

static inline void atlas_fill_u32_rect(uint32_t m[PICA_ATLAS_CELLS][PICA_ATLAS_CELLS],
	int ox, int oy, int ocw, int och, uint32_t v)
{
#if (defined(__3DS__) && defined(PICA_LAYOUT_SPLIT)) || defined(PICA_SIM_ATLAS_SEARCH)
	ps1_atlas_fill_u32_rect(m, ox, oy, ocw, och, v);
#else
	uint32_t *row = &m[oy][ox];
	if (ocw == 2) {
		for (int y = 0; y < och; y++, row += PICA_ATLAS_CELLS) {
			row[0] = v;
			row[1] = v;
		}
	} else if (ocw == 1) {
		for (int y = 0; y < och; y++, row += PICA_ATLAS_CELLS)
			row[0] = v;
	} else if (ocw == 4) {
		for (int y = 0; y < och; y++, row += PICA_ATLAS_CELLS) {
			row[0] = v; row[1] = v; row[2] = v; row[3] = v;
		}
	} else {
		for (int y = 0; y < och; y++, row += PICA_ATLAS_CELLS)
			for (int x = 0; x < ocw; x++)
				row[x] = v;
	}
#endif
}

static inline void atlas_zero_free_u32(uint32_t m[PICA_ATLAS_CELLS][PICA_ATLAS_CELLS],
	const uint32_t cell_rows[PICA_ATLAS_CELLS])
{
#if (defined(__3DS__) && defined(PICA_LAYOUT_SPLIT)) || defined(PICA_SIM_ATLAS_SEARCH)
	ps1_atlas_zero_free_u32(m, cell_rows);
#else
	for (int y = 0; y < PICA_ATLAS_CELLS; y++) {
		uint32_t f = ~cell_rows[y];
		while (f) {
			m[y][__builtin_ctz(f)] = 0;
			f &= f - 1;
		}
	}
#endif
}

static inline void atlas_fill_u64_rect(uint64_t m[PICA_ATLAS_CELLS][PICA_ATLAS_CELLS],
	int ox, int oy, int ocw, int och, uint64_t v)
{
#if (defined(__3DS__) && defined(PICA_LAYOUT_SPLIT)) || defined(PICA_SIM_ATLAS_SEARCH)
	ps1_atlas_fill_u64_rect(m, ox, oy, ocw, och, v);
#else
	for (int y = oy; y < oy + och; y++)
		for (int x = ox; x < ox + ocw; x++)
			m[y][x] = v;
#endif
}

static inline void atlas_select_u32(uint32_t m[PICA_ATLAS_CELLS][PICA_ATLAS_CELLS],
	int cw, int ch, int *bx, int *by)
{
	if (cw == 2 && ch == 2) {
		int anchor = atlas_oldest_2x2_u32(m);
		*bx = (int16_t)anchor;
		*by = anchor >> 16;
	} else
		atlas_oldest_window_u32(m, cw, ch, bx, by);
}

static inline void atlas_select_u64(uint64_t m[PICA_ATLAS_CELLS][PICA_ATLAS_CELLS],
	int cw, int ch, int *bx, int *by)
{
	if (cw == 2 && ch == 2) {
		int anchor = atlas_oldest_2x2(m);
		*bx = (int16_t)anchor;
		*by = anchor >> 16;
	} else
		atlas_oldest_window(m, cw, ch, bx, by);
}

#endif /* PICA_ATLAS_VICTIM_INTERFACE_ONLY */
#endif
