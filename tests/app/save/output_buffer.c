/* Count actual stdio sink calls, including the final flush on close. */
#define _GNU_SOURCE
#include "safefile.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

enum { STATE = 4456448, K = 1024 };
static char image[STATE];
static unsigned calls, limit;
static size_t offset;
static bool fail_last;
static unsigned configured, unbuffered;

int __real_setvbuf(FILE *, char *, int, size_t);
int __wrap_setvbuf(FILE *file, char *buffer, int mode, size_t size)
{
	if (!buffer && mode == _IONBF && size == 0) {
		unbuffered++;
		return __real_setvbuf(file, buffer, mode, size);
	}
	assert(buffer && mode == _IOFBF && (size == 256 * K || size == 64 * K));
	configured++;
	return __real_setvbuf(file, buffer, mode, size);
}

void *__real_malloc(size_t size);
void *__wrap_malloc(size_t size)
{
	return size > limit ? NULL : __real_malloc(size);
}

static ssize_t receive(void *cookie, const char *data, size_t n)
{
	(void)cookie;
	assert(offset + n <= STATE && !memcmp(data, image + offset, n));
	offset += n;
	calls++;
	return fail_last && offset == STATE ? -1 : (ssize_t)n;
}

static unsigned write_state(unsigned chunk, unsigned available, bool fail)
{
	offset = calls = 0;
	limit = available;
	fail_last = fail;
	FILE *f = fopencookie(NULL, "w", (cookie_io_functions_t){ .write = receive });
	assert(f);
	void *buffer = safe_output_buffer(f, STATE);
	assert(!!buffer == (available >= 64 * K));
	for (unsigned i = 0; i < STATE; i += chunk)
		assert(fwrite(image + i, 1, chunk, f) == chunk);
	assert((fclose(f) != 0) == fail);
	free(buffer);
	assert(offset == STATE);
	return calls;
}

int main(void)
{
	for (unsigned i = 0; i < STATE; ++i) image[i] = (char)(i * 17 + i / 257);
	unsigned small = write_state(16 * K, 0, false);
	unsigned regular = write_state(64 * K, 0, false);
	assert(small >= 200 && regular >= 68);
	assert(write_state(16 * K, 256 * K, false) == 17);
	assert(write_state(64 * K, 256 * K, false) == 17);
	assert(write_state(16 * K, 64 * K, false) == 68);
	assert(write_state(64 * K, 256 * K, true) == 17);
	/* Exercise the production temp, copy and readback paths too. */
	const safe_format_t format = {.size = STATE};
	configured = unbuffered = 0;
	assert(safe_write("state", &format, image, true) && configured == 1);
	assert(safe_copy_stage("state", "stage", STATE) && configured == 2);
	assert(safe_compare_files("state", "stage", STATE) && configured == 2 && unbuffered >= 3);
	printf("State sink calls (16/64 KiB chunks): %u/%u to 17/17, 64 KiB fallback and failed close checked\n", small, regular);
}
