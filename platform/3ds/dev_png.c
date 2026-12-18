/* Developer captures are always RGB8. Keep the compressed chunks until the
 * reply length is known, so a failed encode can still send a JSON error. */
#include "dev_png.h"
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

static __attribute__((noinline)) void shot_word(unsigned char *p, unsigned value)
{
	p[0] = value >> 24;
	p[1] = value >> 16;
	p[2] = value >> 8;
	p[3] = value;
}

static void shot_chunk(unsigned char *p, const char *type, unsigned length)
{
	shot_word(p, length);
	memcpy(p + 4, type, 4);
	shot_word(p + 8 + length, crc32(0, p + 4, length + 4));
}

void shot_free(shot_block *block)
{
	while (block) {
		shot_block *next = block->next;
		free(block);
		block = next;
	}
}

shot_block *shot_encode(const unsigned char *pixels, unsigned width, unsigned height, size_t *bytes)
{
	unsigned char row[1 + 400 * 3];
	unsigned y = 0;
	shot_block *head = NULL, **tail = &head;
	z_stream z = {0};
	*bytes = 0;
	if (!width || width > 400 || !height || height > 480 ||
	    deflateInit2(&z, Z_BEST_SPEED, Z_DEFLATED, 15, 8, Z_DEFAULT_STRATEGY) != Z_OK)
		return NULL;

	row[0] = 0;
	int rc = Z_OK;
	while (rc != Z_STREAM_END) {
		shot_block *block = malloc(sizeof(*block));
		if (!block)
			goto fail;
		block->next = NULL;
		block->used = 0;
		unsigned char *p = block->data;
		if (!head) {
			memcpy(p, "\211PNG\r\n\032\n", 8);
			shot_word(p + 16, width);
			shot_word(p + 20, height);
			memcpy(p + 24, "\010\002\0\0\0", 5);
			shot_chunk(p + 8, "IHDR", 13);
			block->used = 33;
			p += 33;
		}
		*tail = block;
		tail = &block->next;
		z.next_out = p + 8;
		z.avail_out = SHOT_BLOCK;
		while (z.avail_out && rc != Z_STREAM_END) {
			if (!z.avail_in && y < height) {
				memcpy(row + 1, pixels, width * 3);
				pixels += width * 3;
				z.next_in = row;
				z.avail_in = 1 + width * 3;
				y++;
			}
			rc = deflate(&z, y == height ? Z_FINISH : Z_NO_FLUSH);
			if (rc != Z_OK && rc != Z_STREAM_END)
				goto fail;
		}
		unsigned n = SHOT_BLOCK - z.avail_out;
		shot_chunk(p, "IDAT", n);
		block->used += 12 + n;
		if (rc == Z_STREAM_END) {
			shot_chunk(p + 12 + n, "IEND", 0);
			block->used += 12;
		}
		*bytes += block->used;
	}
	deflateEnd(&z);
	return head;
fail:
	deflateEnd(&z);
	shot_free(head);
	*bytes = 0;
	return NULL;
}
