// The pencil dots of a box whose cover is on its way: where they are, how many are filled, that the face is made
// plain again, that nothing outside the area is touched, and the clock that fills them.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "../../../app/ui/cover_wait.c"
enum { W = 256, H = 256 };
static uint16_t at(const uint16_t *t, int x, int y)
{
	const uint16_t *row = t + (((y >> 3) * (W >> 3)) << 6);
	int ty = ((y & 1) << 1) | ((y & 2) << 2) | ((y & 4) << 3);
	return row[((x >> 3) << 6) | (x & 1) | ((x & 2) << 1) | ((x & 4) << 2) | ty];
}
static int ink_count(const uint16_t *t, uint16_t ink)
{
	int n = 0;
	for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) n += at(t, x, y) == ink;
	return n;
}
int main(void)
{
	uint16_t *t = malloc(W * H * 2);
	const uint16_t body = 0x1234, ink = 0xef7d;
	for (int i = 0; i < W * H; i++) t[i] = 0xAAAA;   // anything: only the area may change
	cover_wait_paint(t, W, body, ink, 1);   // no dot filled: three rings
	int x0, y0, w, h;
	cover_wait_area(&x0, &y0, &w, &h);
	for (int y = 0; y < H; y++)
		for (int x = 0; x < W; x++) {
			bool in = x >= x0 && x < x0 + w && y >= y0 && y < y0 + h;
			assert(in || at(t, x, y) == 0xAAAA);   // nothing outside the area
			assert(!in || at(t, x, y) == body || at(t, x, y) == ink);
		}
	int rings = ink_count(t, ink);
	assert(rings > 0);
	// each wait step fills one more dot; the middle of a dot is ink only when it is filled
	const int cx[3] = { 52, 64, 76 }, cy = 96;
	int prev = rings;
	for (int wait = 1; wait <= 4; wait++) {
		cover_wait_paint(t, W, body, ink, wait);
		for (int i = 0; i < 3; i++)
			assert((at(t, cx[i], cy) == ink) == (i < wait - 1));
		int n = ink_count(t, ink);
		assert(wait == 1 ? n == rings : n > prev);
		prev = n;
	}
	// the cover arrives (or none exists): the face is plain again, exactly as the body
	cover_wait_paint(t, W, body, ink, 0);
	assert(ink_count(t, ink) == 0);
	for (int y = y0; y < y0 + h; y++) for (int x = x0; x < x0 + w; x++) assert(at(t, x, y) == body);
	// the clock: four steps, round and round, never 0 (0 means "not coming")
	int seen[COVER_WAIT_STEPS + 1] = { 0 };
	for (uint64_t ms = 0; ms < 8 * COVER_WAIT_STEP_MS; ms += 50) {
		int p = cover_wait_phase(ms);
		assert(p >= 1 && p <= COVER_WAIT_STEPS);
		seen[p]++;
	}
	for (int p = 1; p <= COVER_WAIT_STEPS; p++) assert(seen[p]);
	assert(cover_wait_phase(0) == 1 && cover_wait_phase(COVER_WAIT_STEP_MS) == 2 && cover_wait_phase(4 * COVER_WAIT_STEP_MS) == 1);
	free(t);
	puts("PASS cover wait: three pencil dots filling one by one, the area only, plain again when nothing is coming");
	return 0;
}
