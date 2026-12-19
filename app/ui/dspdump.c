// Sound needs the DSP firmware at sdmc:/3ds/dspfirm.cdc, which can't be
// shipped (it's Nintendo's). Every 3DS has it inside the HOME Menu's code,
// so on first start we copy it from there, the way DSP1 does
// (https://github.com/zoogie/DSP1, MIT, (C) 2017 zoogie): read the HOME
// Menu's .code, decompress it, find the "DSP1" image and check its hashes.
#define _GNU_SOURCE
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <mbedtls/sha256.h>
#include <3ds.h>
#include <stddef.h>
#include <strings.h>
#include "app_log.h"
#include "dsp_firmware.h"

#include "bb_paths.h"
#define DSPFIRM BBP_DSP_FIRMWARE_FILE

static const u64 home_menus[] = {
	0x0004003000008F02ULL,   // USA
	0x0004003000008202ULL,   // JPN
	0x0004003000009802ULL,   // EUR
	0x000400300000A102ULL,   // CHN
	0x000400300000A902ULL,   // KOR
	0x000400300000B102ULL,   // TWN
};

static u32 le32(const u8 *p)
{
	return p[0] | (p[1] << 8) | (p[2] << 16) | ((u32)p[3] << 24);
}

// ExeFS .code compression (backwards LZSS), as in ctrtool
static bool lzss_decompress(const u8 *in, u32 in_size, u8 *out, u32 out_size)
{
	// The footer read and the verbatim copy must both stay inside their buffers.
	if (in_size < 8 || out_size < in_size)
		return false;
	u32 top_bottom = le32(in + in_size - 8);
	u32 header_size = (top_bottom >> 24) & 0xff;
	u32 compressed_size = top_bottom & 0xffffff;
	// Both subtractions must leave an offset inside the input.
	if (header_size < 8 || header_size > in_size || compressed_size > in_size)
		return false;
	u32 index = in_size - header_size;
	u32 stop = in_size - compressed_size;
	u32 pos = out_size;

	memset(out, 0, out_size);
	memcpy(out, in, in_size);
	while (index > stop) {
		u8 control = in[--index];
		for (int i = 0; i < 8 && index > stop && pos > 0; i++, control <<= 1) {
			if (control & 0x80) {
				if (index < 2)
					return false;
				index -= 2;
				u32 off = in[index] | (in[index + 1] << 8);
				u32 len = ((off >> 12) & 15) + 3;
				off = (off & 0xfff) + 2;
				if (pos < len)
					return false;
				for (u32 j = 0; j < len; j++) {
					if (pos + off >= out_size)
						return false;
					out[pos - 1] = out[pos + off];
					pos--;
				}
			} else {
				if (pos < 1)
					return false;
				out[--pos] = in[--index];
			}
		}
	}
	return true;
}

// the firmware lists up to 10 segments, each with a SHA-256
static bool hashes_ok(const u8 *firm, u32 size)
{
	if (size < 0x300)
		return false;
	const u8 *seg = firm + 0x120;
	bool any = false;
	for (int i = 0; i < 10; i++, seg += 0x30) {
		u32 off = le32(seg), len = le32(seg + 8);
		if (!len)
			break;
		// Both values come from the file: test before adding so a bogus pair
		// cannot wrap and send the hash past either end.
		if (len > size || off > size - len)
			return false;
		u8 sum[32];
		mbedtls_sha256(firm + off, len, sum, 0);
		if (memcmp(sum, seg + 0x10, 32))
			return false;
		any = true;
	}
	return any;
}

// A file already on the card must be a whole firmware too: a dump cut short by
// a full card must not be mistaken for a good one.
typedef enum { FIRM_ABSENT, FIRM_VALID, FIRM_INVALID, FIRM_UNREADABLE } firmware_status;

static firmware_status firmware_file_status(const char *path)
{
	FILE *f = fopen(path, "rb");
	if (!f) {
		struct stat st;
		return errno == ENOENT && stat(path, &st) != 0 && errno == ENOENT ?
		       FIRM_ABSENT : FIRM_UNREADABLE;
	}
	firmware_status status = FIRM_UNREADABLE;
	u8 *buf = NULL;
	if (fseek(f, 0, SEEK_END) == 0) {
		long n = ftell(f);
		if (n >= 0 && (n <= 0x300 || n > 1024 * 1024))
			status = FIRM_INVALID;
		else if (n > 0 && fseek(f, 0, SEEK_SET) == 0 &&
		         (buf = malloc((size_t)n)) && fread(buf, 1, (size_t)n, f) == (size_t)n && !ferror(f))
			status = memcmp(buf + 0x100, "DSP1", 4) == 0 && le32(buf + 0x104) == (u32)n &&
			         hashes_ok(buf, (u32)n) ? FIRM_VALID : FIRM_INVALID;
	}
	free(buf);
	return fclose(f) == 0 ? status : FIRM_UNREADABLE;
}

static bool install_firmware(const char *tmp)
{
	static const char previous[] = DSPFIRM ".bad";
	firmware_status status = firmware_file_status(DSPFIRM);
	if (status == FIRM_VALID)
		return true;
	if (status == FIRM_UNREADABLE)
		return false;
	if (rename(tmp, DSPFIRM) == 0)
		return true;
	/* Some filesystems refuse rename over an existing name. Park a
	 * proven bad file, keep it if rollback fails, and never unlink it. */
	if (status != FIRM_INVALID || firmware_file_status(DSPFIRM) != FIRM_INVALID ||
	    firmware_file_status(previous) != FIRM_ABSENT || rename(DSPFIRM, previous) != 0)
		return false;
	if (rename(tmp, DSPFIRM) == 0)
		return true;
	if (rename(previous, DSPFIRM) != 0)
		log_printf("dsp: original firmware retained under .bad\n");
	return false;
}

// Write the firmware beside the final name, read it back, and only then publish
// it. An interrupted dump leaves no half firmware at DSPFIRM, and a good older
// file is kept until the new one has verified.
static bool save_firmware(const u8 *firm, u32 size)
{
	static const char tmp[] = DSPFIRM ".tmp";
	mkdir(BBP_PARENT_DIR, 0777);
	FILE *f = fopen(tmp, "wb");
	if (!f)
		return false;
	bool ok = fwrite(firm, 1, size, f) == size;
	if (fclose(f) != 0)
		ok = false;
	if (!ok || firmware_file_status(tmp) != FIRM_VALID) {
		log_printf("dsp: saved firmware did not verify\n");
		remove(tmp);
		return false;
	}
	ok = install_firmware(tmp);
	remove(tmp);
	return ok;
}

static bool dump_from(u64 tid)
{
	u32 archive_path[4] = { (u32)tid, (u32)(tid >> 32), MEDIATYPE_NAND, 0 };
	static const u32 code_path[5] = { 0, 0, 2, 0x646f632e, 0x65 };   // ExeFS ".code"
	Handle fh;
	Result rc = FSUSER_OpenFileDirectly(&fh, (FS_ArchiveID)0x2345678a,
		(FS_Path){ PATH_BINARY, sizeof(archive_path), archive_path },
		(FS_Path){ PATH_BINARY, sizeof(code_path), code_path }, FS_OPEN_READ, 0);
	if (R_FAILED(rc)) {
		log_printf("dsp: HOME Menu %016llx: %08lx\n", tid, rc);
		return false;
	}

	u64 size = 0;
	u32 got = 0;
	u8 *packed = NULL, *code = NULL;
	bool ok = false;
	if (R_SUCCEEDED(FSFILE_GetSize(fh, &size)) && size > 8 && size < 32 * 1024 * 1024 &&
	    (packed = malloc(size)) && R_SUCCEEDED(FSFILE_Read(fh, &got, 0, packed, size)) && got == size) {
		u32 extra_size = le32(packed + size - 4);
		u32 code_size = 0;
		// A bogus extra size must not wrap the output allocation back below the input.
		if (extra_size <= 32 * 1024 * 1024)
			code_size = extra_size + (u32)size;
		if (code_size)
			code = malloc(code_size);
		if (code && lzss_decompress(packed, size, code, code_size)) {
			u8 *magic = memmem(code, code_size, "DSP1", 4);
			// The size word needs four more bytes after the marker itself.
			if (magic && magic - code >= 0x100 && code_size - (size_t)(magic - code) >= 8) {
				u8 *firm = magic - 0x100;
				u32 firm_size = le32(magic + 4);
				// Compare within the buffer instead of wrapping a pointer with a bogus size.
				if (firm_size > 0x300 && firm_size <= code_size - (size_t)(firm - code) &&
				    hashes_ok(firm, firm_size))
					ok = save_firmware(firm, firm_size);
			}
		}
		log_printf("dsp: HOME Menu %016llx: %s\n", tid, ok ? "firmware saved" : "no usable firmware");
	}
	FSFILE_Close(fh);
	free(packed);
	free(code);
	return ok;
}

// true when the firmware is there (already, or copied now)
bool dsp_firmware_ensure(void)
{
	firmware_status status = firmware_file_status(DSPFIRM);
	if (status == FIRM_VALID)
		return true;
	if (status == FIRM_UNREADABLE) {
		log_printf("dsp: could not read existing firmware; left in place\n");
		return false;
	}
	if (status == FIRM_INVALID)
		log_printf("dsp: existing firmware is not usable\n");
	for (size_t i = 0; i < sizeof(home_menus) / sizeof(home_menus[0]); i++)
		if (dump_from(home_menus[i]))
			return true;
	return false;
}
