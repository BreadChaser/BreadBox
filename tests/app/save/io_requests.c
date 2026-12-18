/* Regression test: count stat/fstat/fread/setvbuf work in safefile read, read-back,
 * copy and compare paths, including 64 KiB and 4 KiB OOM fallbacks. */
#define _GNU_SOURCE
#include "safefile.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "../../common/test_tmpdir.h"

enum { STATE = 4456448, K = 1024 };
static unsigned char image[STATE];
static struct {
	unsigned stats, fstats, reads, unbuf;
	unsigned long long read_bytes, req_bytes;
} io;
static bool counting;
static size_t malloc_limit = (size_t)-1;

int __real_stat(const char *, struct stat *);
int __wrap_stat(const char *p, struct stat *st)
{
	if (counting) io.stats++;
	return __real_stat(p, st);
}

int __real_fstat(int, struct stat *);
int __wrap_fstat(int fd, struct stat *st)
{
	if (counting) io.fstats++;
	return __real_fstat(fd, st);
}

size_t __real_fread(void *, size_t, size_t, FILE *);
size_t __wrap_fread(void *p, size_t s, size_t n, FILE *f)
{
	size_t got = __real_fread(p, s, n, f);
	if (counting) {
		io.reads++;
		io.req_bytes += (unsigned long long)s * n;
		io.read_bytes += (unsigned long long)s * got;
	}
	return got;
}

int __real_setvbuf(FILE *, char *, int, size_t);
int __wrap_setvbuf(FILE *f, char *buf, int mode, size_t size)
{
	if (counting && !buf && mode == _IONBF && size == 0) io.unbuf++;
	return __real_setvbuf(f, buf, mode, size);
}

void *__real_malloc(size_t);
void *__wrap_malloc(size_t size)
{
	if (size > malloc_limit) return NULL;
	return __real_malloc(size);
}

static void reset_io(size_t limit)
{
	memset(&io, 0, sizeof io);
	malloc_limit = limit;
	counting = true;
}

int main(void)
{
	char tmp[4096];
	assert(test_mkdtemp(tmp, sizeof tmp, "sf-io") && !chdir(tmp));
	for (unsigned i = 0; i < STATE; i++) image[i] = (unsigned char)(i * 31 + i / 251);
	const safe_format_t fmt = { .size = STATE };
	assert(safe_write("state", &fmt, image, true));

	/* 1. safe_load(4.45 MiB): 0 stat(), 1 fstat(), 17 fread() at 256 KiB + _IONBF. */
	safe_info_t info;
	reset_io((size_t)-1);
	void *loaded = safe_load("state", &fmt, 0, &info);
	counting = false;
	assert(loaded && info.outcome == SAFE_LOADED && !memcmp(loaded, image, STATE));
	assert(io.stats == 0 && io.fstats == 1 && io.reads == 17 && io.unbuf == 1 && io.read_bytes == STATE);
	printf("safe_load: stats=%u fstats=%u reads=%u unbuf=%u bytes=%llu\n",
		io.stats, io.fstats, io.reads, io.unbuf, io.read_bytes);
	safe_release(loaded);

	/* 2. safe_read_candidate (read_through): 0 stat(), 1 fstat(), <=18 fread() at 256 KiB; 64 KiB and 4 KiB fallbacks. */
	reset_io((size_t)-1);
	assert(safe_read_candidate("state") == SAFE_NAME_PRESENT);
	counting = false;
	assert(io.stats == 0 && io.fstats == 1 && io.reads <= 18 && io.unbuf == 1 && io.read_bytes == STATE && io.req_bytes == STATE + 1);
	printf("read_through(256K): stats=%u fstats=%u reads=%u bytes=%llu req=%llu\n", io.stats, io.fstats, io.reads, io.read_bytes, io.req_bytes);

	reset_io(64 * K);
	assert(safe_read_candidate("state") == SAFE_NAME_PRESENT);
	counting = false;
	assert(io.stats == 0 && io.reads == 69 && io.read_bytes == STATE);

	reset_io(0);
	assert(safe_read_candidate("state") == SAFE_NAME_PRESENT);
	counting = false;
	assert(io.stats == 0 && io.reads == 1089 && io.read_bytes == STATE);

	/* 3. safe_verify (reads_back): 17 fread() at 256 KiB, 68 at 64 KiB, 1088 on 4 KiB stack fallback. */
	reset_io((size_t)-1);
	assert(safe_verify("state", image, STATE));
	counting = false;
	assert(io.reads == 17 && io.unbuf == 1 && io.read_bytes == STATE);
	printf("safe_verify(256K): reads=%u unbuf=%u bytes=%llu\n", io.reads, io.unbuf, io.read_bytes);

	reset_io(0);
	assert(safe_verify("state", image, STATE));
	counting = false;
	assert(io.reads == 1088 && io.read_bytes == STATE);

	/* 4. safe_copy_stage + safe_compare_files: 17 reads to copy + 68 reads (34x2 at 128 KiB) to compare. */
	reset_io((size_t)-1);
	assert(safe_copy_stage("state", "stage", STATE));
	counting = false;
	assert(io.reads == 17 + 68 && io.unbuf == 3 && io.read_bytes == 3ULL * STATE);
	printf("safe_copy_stage: reads=%u unbuf=%u bytes=%llu\n", io.reads, io.unbuf, io.read_bytes);

	reset_io(0);
	assert(safe_compare_files("state", "stage", STATE));
	counting = false;
	assert(io.reads == 2176 && io.read_bytes == 2ULL * STATE);

	/* 5. Small/medium file (32 KiB GBA SRAM): read_through clamps unbuffered fread to remaining size. */
	FILE *sf = fopen("sram.sav", "wb");
	assert(sf && fwrite(image, 1, 32 * K, sf) == 32 * K && !fclose(sf));
	reset_io((size_t)-1);
	assert(safe_read_candidate("sram.sav") == SAFE_NAME_PRESENT);
	counting = false;
	assert(io.stats == 0 && io.fstats == 1 && io.reads == 2 && io.unbuf == 1 &&
		io.read_bytes == 32 * K && io.req_bytes == 32 * K + 1);
	printf("read_through(32K): reads=%u bytes=%llu req=%llu\n", io.reads, io.read_bytes, io.req_bytes);

	puts("io_requests: PASS");
	return 0;
}
