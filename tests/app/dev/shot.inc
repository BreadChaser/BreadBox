/* Exercise the transport's encoder, including its error reply, without a display. */
#include <png.h>

static unsigned shot_read32(const unsigned char *p)
{
	return (unsigned)p[0] << 24 | (unsigned)p[1] << 16 | (unsigned)p[2] << 8 | p[3];
}

static void check_shot(unsigned width, unsigned height, bool noise)
{
	size_t size = width * height * 3, bytes, at = 0, packed = 0;
	unsigned char *pixels = malloc(size), *decoded = malloc(size);
	assert(pixels && decoded);
	uint32_t seed = 137;
	for (size_t i = 0; i < size; ++i) {
		seed = seed * 1664525u + 1013904223u;
		pixels[i] = noise ? seed >> 24 : (i / (3 * width) + (i % 3) * 57) & 255;
	}
	shot_block *png = shot_encode(pixels, width, height, &bytes);
	assert(png && bytes && (!noise || png->next));
	unsigned char *buf = malloc(bytes), *stream = malloc(bytes);
	assert(buf && stream);
	for (shot_block *b = png; b; b = b->next) {
		assert(b->used <= bytes - at);
		memcpy(buf + at, b->data, b->used);
		at += b->used;
	}
	shot_free(png);
	assert(at == bytes && bytes >= 57 && !memcmp(buf, "\211PNG\r\n\032\n", 8));
	for (at = 8; at < bytes;) {
		assert(bytes - at >= 12);
		unsigned n = shot_read32(buf + at);
		assert(n <= bytes - at - 12);
		unsigned char *type = buf + at + 4;
		assert(shot_read32(type + 4 + n) == crc32(0, type, n + 4));
		if (at == 8)
			assert(!memcmp(type, "IHDR", 4) && n == 13 && type[12] == 8 && type[13] == 2);
		else if (at + n + 12 == bytes)
			assert(!memcmp(type, "IEND", 4) && !n);
		else {
			assert(!memcmp(type, "IDAT", 4));
			memcpy(stream + packed, type + 4, n);
			packed += n;
		}
		at += n + 12;
	}
	uLongf raw_size = size + height;
	unsigned char *raw = malloc(raw_size);
	assert(raw && uncompress(raw, &raw_size, stream, packed) == Z_OK && raw_size == size + height);
	for (unsigned y = 0; y < height; ++y)
		assert(raw[y * (width * 3 + 1)] == 0);
	png_image image = {0};
	image.version = PNG_IMAGE_VERSION;
	assert(png_image_begin_read_from_memory(&image, buf, bytes));
	assert(image.width == width && image.height == height);
	image.format = PNG_FORMAT_RGB;
	assert(png_image_finish_read(&image, NULL, decoded, 0, NULL));
	assert(!memcmp(decoded, pixels, size));
	png_image_free(&image);
	free(raw);
	free(stream);
	free(buf);
	free(decoded);
	free(pixels);
}

static void check_shots(void)
{
	for (int noise = 0; noise <= 1; noise++) {
		check_shot(320, 240, noise);
		check_shot(400, 240, noise);
		check_shot(400, 480, noise);
	}
	int fds[2];
	assert(!socketpair(AF_UNIX, SOCK_STREAM, 0, fds));
	LightLock_Init(&lock);
	shot_height = 480;
	shot_pixels = calloc(400 * 480, 3);
	assert(shot_pixels);
	shot_reply = true;
	fail_allocation = true;
	assert(encode_shot(fds[0]));
	fail_allocation = false;
	assert(!shot_pixels);
	close(fds[0]);
	char reply_buf[128] = {0};
	assert(read(fds[1], reply_buf, sizeof(reply_buf)-1) > 0);
	assert(!strcmp(reply_buf, "JSON 31\n{\"error\":\"PNG encoding failed\"}"));
	close(fds[1]);
	pthread_mutex_destroy(&lock);
	puts("Developer PNG pixels, chunks, CRCs and allocation failure PASS");
}
