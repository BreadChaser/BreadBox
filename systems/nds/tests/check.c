/* Host test of the Nintendo DS header checks and the stand-in core. GPL-2.0-or-later.
 * check FIXTURE.nds : the fixture made by make-rom.py. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nds_header.h"
#include "nds_stub.h"

static uint8_t file[0x1000];
static size_t size;

static uint32_t hash(const uint16_t *px)
{
	uint32_t h = 2166136261u;
	for (int i = 0; i < BB_NDS_W * BB_NDS_H; i++)
		h = (h ^ px[i]) * 16777619u;
	return h;
}

static void fix_crc(uint8_t *head)
{
	uint16_t crc = bb_nds_crc16(head, 0x15E);
	head[0x15E] = (uint8_t)crc;
	head[0x15F] = (uint8_t)(crc >> 8);
}

static void header_cases(void)
{
	bb_nds_header h;
	assert(bb_nds_header_parse(file, size, size, &h));
	assert(!strcmp(h.game_code, "BBTE") && h.arm9_size == 0x100 && h.arm7_size == 0x100);
	assert(bb_nds_crc16((const uint8_t *)"123456789", 9) == 0x4B37);   /* CRC-16/MODBUS check value */
	assert(!bb_nds_header_parse(file, BB_NDS_HEADER_SIZE - 1, size, NULL));   /* short head */
	assert(!bb_nds_header_parse(file, size, size - 1, NULL));                 /* ARM7 code past the end */
	assert(!bb_nds_header_parse(NULL, size, size, NULL));
	uint8_t bad[BB_NDS_HEADER_SIZE];
	memcpy(bad, file, sizeof(bad));
	bad[0x0C] ^= 1;   /* a changed byte, stale checksum */
	assert(!bb_nds_header_parse(bad, sizeof(bad), size, NULL));
	memcpy(bad, file, sizeof(bad));
	bad[0x20] = 0; bad[0x21] = 1;   /* ARM9 code at 0x100, inside the header */
	fix_crc(bad);
	assert(!bb_nds_header_parse(bad, sizeof(bad), size, NULL));
	memcpy(bad, file, sizeof(bad));
	bad[0x2C] = bad[0x2D] = bad[0x2E] = 0; bad[0x2F] = 0x80;   /* ARM9 size far past the file */
	fix_crc(bad);
	assert(!bb_nds_header_parse(bad, sizeof(bad), size, NULL));
	memcpy(bad, file, sizeof(bad));
	bad[0x14] = 40;   /* capacity out of range */
	fix_crc(bad);
	assert(!bb_nds_header_parse(bad, sizeof(bad), size, NULL));
	assert(!bb_nds_header_parse(file, size, (uint64_t)1 << 40, NULL));   /* far over the capacity */
}

static void stub_cases(void)
{
	static bb_nds_stub a, b;
	bb_nds_input none = {0}, touch = {.keys = BB_NDS_A | BB_NDS_START, .touching = true, .touch_x = 100, .touch_y = 60};
	bb_nds_stub_reset(&a);
	bb_nds_stub_reset(&b);
	for (int i = 0; i < 120; i++) {   /* deterministic: same inputs, same pictures */
		bb_nds_stub_frame(&a, i % 3 ? &none : &touch);
		bb_nds_stub_frame(&b, i % 3 ? &none : &touch);
		assert(hash(a.top) == hash(b.top) && hash(a.bottom) == hash(b.bottom));
	}
	bb_nds_stub_reset(&a);
	bb_nds_stub_frame(&a, &none);
	uint32_t top0 = hash(a.top);
	bb_nds_stub_frame(&a, &none);
	assert(hash(a.top) != top0);                       /* the frames advance */
	assert(hash(a.top) != hash(a.bottom));             /* the two pictures differ */
	assert(a.top[0] == 0xF800 && a.top[BB_NDS_W - 1] == 0x07E0);                       /* red, green */
	assert(a.top[(BB_NDS_H - 1) * BB_NDS_W] == 0x001F && a.top[BB_NDS_W * BB_NDS_H - 1] == 0xFFFF);  /* blue, white */
	assert(a.bottom[0] == 0xF800 && a.bottom[BB_NDS_W * BB_NDS_H - 1] == 0xFFFF);
	/* The stylus cross shows on the bottom picture only, and at the point touched. */
	bb_nds_stub c;
	bb_nds_stub_reset(&c);
	bb_nds_stub_frame(&c, &touch);
	assert(c.bottom[60 * BB_NDS_W + 100] == 0xFFFF && c.bottom[60 * BB_NDS_W + 110] == 0xFFFF);
	bb_nds_stub_reset(&a);
	bb_nds_stub_frame(&a, &none);
	assert(a.bottom[60 * BB_NDS_W + 100] != 0xFFFF);
	/* A touch at the very corner clips, never writes outside the picture (the sanitizers watch). */
	bb_nds_input edge = {.touching = true, .touch_x = 0, .touch_y = 0};
	bb_nds_stub_frame(&a, &edge);
	edge.touch_x = BB_NDS_W - 1; edge.touch_y = BB_NDS_H - 1;
	bb_nds_stub_frame(&a, &edge);
	edge.touch_x = 400; edge.touch_y = 400;   /* outside: ignored */
	bb_nds_stub_frame(&a, &edge);
	/* Held buttons light their squares. */
	bb_nds_input keys = {.keys = BB_NDS_A};
	bb_nds_stub_frame(&a, &keys);
	assert(a.top[(BB_NDS_H - 33) * BB_NDS_W + 10] == 0xFFFF);
	/* The frame counter wraps without trouble. */
	a.frame = 0xFFFFFFFFu;
	bb_nds_stub_frame(&a, &none);
	assert(a.frame == 0);
}

static void touch_cases(void)
{
	unsigned x, y;
	assert(bb_nds_touch_to_screen(160, 120, &x, &y) && x == 128 && y == 96);   /* the middle */
	assert(bb_nds_touch_to_screen(32, 24, &x, &y) && x == 0 && y == 0);        /* first pixel */
	assert(bb_nds_touch_to_screen(287, 215, &x, &y) && x == 255 && y == 191);  /* last pixel */
	assert(!bb_nds_touch_to_screen(31, 100, &x, &y) && !bb_nds_touch_to_screen(288, 100, &x, &y));
	assert(!bb_nds_touch_to_screen(100, 23, &x, &y) && !bb_nds_touch_to_screen(100, 216, &x, &y));
	/* The fit view: both pictures at 1.25x, the bottom one fills the pad; every pad pixel lands inside the picture. */
	bb_nds_view_set(true, false);
	assert(bb_nds_view_scale() == 1.25f);
	assert(bb_nds_touch_to_screen(0, 0, &x, &y) && x == 0 && y == 0);
	assert(bb_nds_touch_to_screen(319, 239, &x, &y) && x == 255 && y == 191);
	assert(bb_nds_touch_to_screen(160, 120, &x, &y) && x == 128 && y == 96);
	for (unsigned py = 0; py < 240; py++)
		for (unsigned px = 0; px < 320; px++)
			assert(bb_nds_touch_to_screen(px, py, &x, &y) && x < 256 && y < 192);
	bb_nds_view_set(false, true);
	assert(bb_nds_view_scale() == 1.0f && bb_nds_view_smooth());
	assert(!bb_nds_touch_to_screen(0, 0, &x, &y));
	bb_nds_view_set(false, false);
}

int main(int argc, char **argv)
{
	if (argc != 2)
		return 2;
	FILE *f = fopen(argv[1], "rb");
	assert(f);
	size = fread(file, 1, sizeof(file), f);
	fclose(f);
	assert(size == 0x500);
	header_cases();
	stub_cases();
	touch_cases();
	puts("nds: header checks, stand-in core and touch mapping PASS");
	return 0;
}
