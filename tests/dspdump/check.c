// Host test: the DSP firmware dump validates what is on the card and never
// publishes a short or unverified file. Run: bash tests/dspdump/run.sh
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <openssl/evp.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "3ds.h"
#include "app_log.h"

void log_printf(const char *fmt, ...)
{
	(void)fmt;
}

// The HOME Menu's .code, served by the fake FS. dump_from copies it verbatim
// (an 8-byte footer with no compressed data; last 4 bytes zero: code_size == size).
static const u8 *fake_code;
static u32 fake_code_size;
static int fs_opens;
static int fs_fail_open;

Result FSUSER_OpenFileDirectly(Handle *out, FS_ArchiveID id, FS_Path archive_path,
	FS_Path file_path, u32 flags, u32 attributes)
{
	(void)id;
	(void)archive_path;
	(void)file_path;
	(void)flags;
	(void)attributes;
	fs_opens++;
	if (fs_fail_open || !fake_code)
		return -1;
	*out = 1;
	return 0;
}

Result FSFILE_GetSize(Handle h, u64 *size)
{
	(void)h;
	*size = fake_code_size;
	return 0;
}

Result FSFILE_Read(Handle h, u32 *bytes, u64 offset, void *buf, u32 len)
{
	(void)h;
	if (offset > fake_code_size)
		return -1;
	u32 n = fake_code_size - (u32)offset;
	if (n > len)
		n = len;
	memcpy(buf, fake_code + offset, n);
	*bytes = n;
	return 0;
}

Result FSFILE_Close(Handle h)
{
	(void)h;
	return 0;
}

// The two ways a card write can fail after fopen succeeded.
size_t __real_fwrite(const void *p, size_t size, size_t n, FILE *f);
int __real_fclose(FILE *f);
static int short_write, bad_close;
static int fail_open, short_read, fail_alloc, fail_publish, fail_rollback;

FILE *__real_fopen(const char *path, const char *mode);
FILE *__wrap_fopen(const char *path, const char *mode)
{
	if (fail_open) {
		errno = fail_open;
		fail_open = 0;
		return NULL;
	}
	return __real_fopen(path, mode);
}

size_t __real_fread(void *p, size_t size, size_t n, FILE *f);
size_t __wrap_fread(void *p, size_t size, size_t n, FILE *f)
{
	if (short_read) {
		short_read = 0;
		n /= 2;
	}
	return __real_fread(p, size, n, f);
}

void *__real_malloc(size_t n);
void *__wrap_malloc(size_t n)
{
	if (fail_alloc) {
		fail_alloc = 0;
		return NULL;
	}
	return __real_malloc(n);
}

int __real_rename(const char *from, const char *to);
int __wrap_rename(const char *from, const char *to)
{
	if ((fail_publish && strstr(from, ".tmp")) || (fail_rollback && strstr(from, ".bad"))) {
		fail_publish -= !!strstr(from, ".tmp");
		errno = EIO;
		return -1;
	}
	return __real_rename(from, to);
}

size_t __wrap_fwrite(const void *p, size_t size, size_t n, FILE *f)
{
	if (short_write) {
		short_write = 0;
		size_t half = n / 2;
		__real_fwrite(p, size, half, f);
		return half;
	}
	return __real_fwrite(p, size, n, f);
}

int __wrap_fclose(FILE *f)
{
	int r = __real_fclose(f);
	if (bad_close) {
		bad_close = 0;
		return EOF;
	}
	return r;
}

#include "../../app/ui/dspdump.c"

static u8 code[0x800], firmware[0x400];

static void put32(u8 *p, u32 v)
{
	p[0] = (u8)v;
	p[1] = (u8)(v >> 8);
	p[2] = (u8)(v >> 16);
	p[3] = (u8)(v >> 24);
}

static void sha256(const u8 *in, size_t n, u8 out[32])
{
	unsigned int got = 0;
	EVP_Digest(in, n, out, &got, EVP_sha256(), NULL);
}

// A whole packed .code with one hashed firmware segment at code + 0x20.
static void build_code(void)
{
	memset(code, 0, sizeof(code));
	memset(firmware, 0, sizeof(firmware));
	for (int i = 0; i < 16; i++)
		firmware[0x300 + i] = (u8)(0xa0 + i);
	put32(firmware + 0x120, 0x300);       // segment offset
	put32(firmware + 0x128, 16);          // segment length
	sha256(firmware + 0x300, 16, firmware + 0x130);
	memcpy(firmware + 0x100, "DSP1", 4);  // magic - 0x100 == firmware
	put32(firmware + 0x104, 0x400);       // firm_size
	memcpy(code + 0x20, firmware, sizeof(firmware));
	put32(code + sizeof(code) - 8, 8u << 24);
}

static long file_size(const char *path)
{
	FILE *f = fopen(path, "rb");
	if (!f)
		return -1;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fclose(f);
	return n;
}

static void compare_file(const char *path, const u8 *want, size_t n)
{
	FILE *f = fopen(path, "rb");
	assert(f);
	u8 got[0x400];
	assert(fread(got, 1, sizeof(got), f) == n);
	assert(!fclose(f));
	assert(!memcmp(got, want, n));
}

static void write_raw(const char *path, const u8 *p, size_t n)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	assert(fd >= 0);
	assert(write(fd, p, n) == (ssize_t)n);
	close(fd);
}

static void clean_files(void)
{
	remove(DSPFIRM);
	remove(DSPFIRM ".tmp");
	remove(DSPFIRM ".bad");
}

static void assert_no_dump(void)
{
	clean_files();
	assert(!dump_from(0x0004003000008F02ULL));
	assert(file_size(DSPFIRM) == -1);
	assert(file_size(DSPFIRM ".tmp") == -1);
	assert(file_size(DSPFIRM ".bad") == -1);
}

int main(void)
{
	assert(!mkdir("dsp", 0700));
	clean_files();
	build_code();
	fake_code = code;
	fake_code_size = sizeof(code);

	// A whole code dumps, verifies and leaves no staging file.
	fs_opens = 0;
	assert(dsp_firmware_ensure());
	assert(fs_opens == 1);
	assert(file_size(DSPFIRM) == 0x400);
	compare_file(DSPFIRM, firmware, sizeof(firmware));
	assert(file_size(DSPFIRM ".tmp") == -1);

	// A good file on the card is used without opening the HOME Menu.
	fs_opens = 0;
	fs_fail_open = 1;
	assert(dsp_firmware_ensure());
	assert(fs_opens == 0);
	fs_fail_open = 0;

	int *faults[] = { &short_read, &fail_alloc, &bad_close };
	for (size_t i = 0; i < sizeof(faults) / sizeof(faults[0]); ++i) {
		*faults[i] = 1;
		assert(!dsp_firmware_ensure() && !fs_opens);
		compare_file(DSPFIRM, firmware, sizeof(firmware));
	}
	fail_open = EIO;
	assert(!dsp_firmware_ensure() && !fs_opens);
	fail_open = ENOENT;   // stat still sees the existing shared file
	assert(!dsp_firmware_ensure() && !fs_opens);
	compare_file(DSPFIRM, firmware, sizeof(firmware));

	// A short write leaves the old good file alone and no staging file.
	short_write = 1;
	assert(!dump_from(0x0004003000008F02ULL));
	assert(file_size(DSPFIRM) == 0x400);
	compare_file(DSPFIRM, firmware, sizeof(firmware));
	assert(file_size(DSPFIRM ".tmp") == -1);

	// A failed fclose is the same as a short write.
	bad_close = 1;
	assert(!dump_from(0x0004003000008F02ULL));
	assert(file_size(DSPFIRM) == 0x400);
	compare_file(DSPFIRM, firmware, sizeof(firmware));
	assert(file_size(DSPFIRM ".tmp") == -1);

	// A cut-short dump is not accepted: it is replaced with a whole one.
	u8 zeros[0x400] = { 0 };
	write_raw(DSPFIRM, zeros, sizeof(zeros));
	fail_publish = 2;
	assert(!dump_from(0x0004003000008F02ULL) && !fail_publish);
	compare_file(DSPFIRM, zeros, sizeof(zeros));

	fail_publish = 2;
	fail_rollback = 1;
	assert(!dump_from(0x0004003000008F02ULL) && !fail_publish);
	assert(file_size(DSPFIRM) == -1);
	compare_file(DSPFIRM ".bad", zeros, sizeof(zeros));
	fail_rollback = 0;
	clean_files();

	write_raw(DSPFIRM, zeros, sizeof(zeros));
	fs_opens = 0;
	assert(dsp_firmware_ensure());
	assert(fs_opens == 1);
	compare_file(DSPFIRM, firmware, sizeof(firmware));

	// Too small is not accepted either.
	write_raw(DSPFIRM, zeros, 4);
	assert(dsp_firmware_ensure());
	compare_file(DSPFIRM, firmware, sizeof(firmware));

	// A wrong digest is refused, and no file is published.
	clean_files();
	firmware[0x300] ^= 1;
	memcpy(code + 0x20, firmware, sizeof(firmware));
	assert(!dump_from(0x0004003000008F02ULL));
	assert(file_size(DSPFIRM) == -1);
	assert(file_size(DSPFIRM ".tmp") == -1);

	// A segment pair that would wrap u32 is refused before hashing.
	build_code();
	put32(firmware + 0x120, 0xfffffff0);
	put32(firmware + 0x128, 0x20);
	memcpy(code + 0x20, firmware, sizeof(firmware));
	assert(!dump_from(0x0004003000008F02ULL));

	// An extra size that would wrap the output allocation is refused.
	build_code();
	put32(code + sizeof(code) - 4, 0xfffffff0);
	assert_no_dump();

	// Both header lengths must leave the compressed stream inside a short file.
	u8 bad_headers[] = { 0, 0xff };
	for (size_t i = 0; i < sizeof(bad_headers); i++) {
		build_code();
		fake_code_size = 0x20;
		put32(code + fake_code_size - 8, (u32)bad_headers[i] << 24);
		assert_no_dump();
	}
	fake_code_size = sizeof(code);

	// The compressed length cannot reach before the start of the file.
	build_code();
	put32(code + sizeof(code) - 8, (8u << 24) | (sizeof(code) + 1));
	assert_no_dump();

	// Three 18-byte copies and 16 literals put the only marker six bytes from
	// the end of a valid decompressed stream, too close for its size word.
	static const u8 compressed_tail[] = {
		0x00, 0xf0, 0x00, 0xf0, 0x00, 0xf0, 0xe0,
		0, 0, 0, 0, 0, 0, 0, 0, 0,
		0, 0, 'D', 'S', 'P', '1', 0, 0, 0,
	};
	build_code();
	memset(code + 0x120, 0, 4);
	memcpy(code + sizeof(code) - 33, compressed_tail, sizeof(compressed_tail));
	put32(code + sizeof(code) - 8, (8u << 24) | 33);
	put32(code + sizeof(code) - 4, 37);
	assert_no_dump();

	// A firmware size cannot wrap the end pointer or pass the end of the code.
	build_code();
	put32(firmware + 0x104, 0xfffffff0);
	memcpy(code + 0x20, firmware, sizeof(firmware));
	assert_no_dump();

	puts("PASS: DSP firmware validates and publishes only a whole verified dump");
	return 0;
}
