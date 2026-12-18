#include <string.h>
#include <stdlib.h>

#include "bb_forwarder_identity.h"
#include "bb_forwarder_tx.h"
#include "boxart.h"

#ifdef BB_FORWARDER_OVERLAY_BUILD
#include "forwarder_context.h"
#define boxart_serial_norm (bb_forwarder_io->serial)
#endif

enum { SECTOR = 2048, DIRECTORY_LIMIT = 128 * 1024 };

typedef struct {
	uint32_t sector, bytes;
	bool folder;
} file_record;

static uint32_t le32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void put32(uint8_t *p, uint32_t n)
{
	for (unsigned i = 0; i < 4; ++i)
		p[i] = (uint8_t)(n >> (i * 8));
}

static file_record record(const uint8_t *p)
{
	return (file_record){le32(p + 2), le32(p + 10), (p[25] & 2) != 0};
}

static unsigned uppercase(unsigned c)
{
	return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
}

static bool same_name(const uint8_t *name, size_t size, const char *part, size_t len)
{
	// The boot entry commonly leaves off the ISO9660 file version.
	if (size >= 2 && name[size - 2] == ';' && name[size - 1] == '1')
		size -= 2;
	if (len >= 2 && part[len - 2] == ';' && part[len - 1] == '1')
		len -= 2;
	if (size != len)
		return false;
	for (size_t i = 0; i < len; ++i)
		if (uppercase(name[i]) != uppercase((unsigned char)part[i]))
			return false;
	return true;
}

static bool inside(file_record file, uint32_t track)
{
	return file.bytes && file.sector < track &&
		((uint64_t)file.bytes + SECTOR - 1) / SECTOR <= track - file.sector;
}

static bool lookup(bb_forwarder_read_sector read, void *ctx, uint32_t track, file_record dir,
		   const char *path, file_record *result, uint8_t buf[SECTOR])
{
	while (*path && dir.folder && dir.bytes <= DIRECTORY_LIMIT && inside(dir, track)) {
		size_t len = 0;
		while (path[len] && path[len] != '\\' && path[len] != '/')
			++len;
		bool found = false;
		for (uint32_t at = 0; at < dir.bytes && !found; at += SECTOR) {
			if (!read(ctx, dir.sector + at / SECTOR, buf))
				return false;
			size_t size = dir.bytes - at < SECTOR ? dir.bytes - at : SECTOR;
			for (size_t i = 0; i < size && buf[i]; i += buf[i]) {
				const uint8_t *p = buf + i;
				if (p[0] < 34 || p[0] > size - i || p[32] > p[0] - 33)
					return false;
				if (same_name(p + 33, p[32], path, len)) {
					*result = record(p);
					found = true;
					break;
				}
			}
		}
		if (!found || !inside(*result, track))
			return false;
		if (!path[len])
			return !result->folder;
		dir = *result;
		path += len + 1;
	}
	return false;
}

static bool space(unsigned c)
{
	return c == ' ' || c == '\r' || c == '\n' || c == '\t';
}

static bool boot_path(const uint8_t *bytes, size_t size, char out[256])
{
	static const char marker[] = "cdrom:";
	for (size_t i = 0; i + sizeof(marker) <= size; ++i) {
		size_t j = 0;
		while (j < sizeof(marker) - 1 &&
		       uppercase(bytes[i + j]) == uppercase(marker[j]))
			++j;
		if (j != sizeof(marker) - 1)
			continue;
		i += j;
		while (i < size && (bytes[i] == '\\' || bytes[i] == '/'))
			++i;
		size_t start = i;
		while (i < size && bytes[i] && !space(bytes[i]))
			++i;
		if (i > start && i - start < 256) {
			memcpy(out, bytes + start, i - start);
			out[i - start] = 0;
			return true;
		}
	}
	return false;
}

bool bb_forwarder_ps1_disc(bb_forwarder_read_sector read, void *ctx, uint32_t track,
			  uint8_t out[BB_FORWARDER_DISC_ID_SIZE])
{
	uint8_t buf[SECTOR];
	if (track <= 16 || !read(ctx, 16, buf) || memcmp(buf, "\1CD001\1", 7) || buf[156] < 34)
		return false;
	file_record root = record(buf + 156), exe, cnf;
	char path[256];
	bool configured = lookup(read, ctx, track, root, "SYSTEM.CNF;1", &cnf, buf);
	if (configured) {
		if (!read(ctx, cnf.sector, buf) ||
		    !boot_path(buf, cnf.bytes < SECTOR ? cnf.bytes : SECTOR, path))
			return false;
	} else {
		memcpy(path, "PSX.EXE;1", sizeof("PSX.EXE;1"));
	}
	if (!lookup(read, ctx, track, root, path, &exe, buf) || exe.bytes < SECTOR ||
	    !read(ctx, exe.sector, buf) || memcmp(buf, "PS-X EXE", 8))
		return false;

	// Match CdromExeHash: FNV-1a over the original EXE header and declared text.
	// The boot parser runs outside the core and never changes its region, hacks,
	// pads or memory cards while checking a candidate.
	uint32_t text = le32(buf + 28);
	if (text > 0x200000 || text > exe.bytes - SECTOR)
		return false;
	uint32_t hash = 2166136261u;
	for (uint32_t off = 0, bytes = SECTOR + text; off < bytes; off += SECTOR) {
		if (off && !read(ctx, exe.sector + off / SECTOR, buf))
			return false;
		size_t count = bytes - off < SECTOR ? bytes - off : SECTOR;
		for (size_t i = 0; i < count; ++i)
			hash = (hash ^ buf[i]) * 16777619u;
	}
	memset(out, 0, BB_FORWARDER_DISC_ID_SIZE);
	char serial[10] = {0};
	const char *last = path;
	for (const char *p = path; *p; ++p)
		if (*p == '\\' || *p == '/')
			last = p + 1;
	if (configured && boxart_serial_norm(last, serial) && strlen(serial) == 9 && strcmp(serial, "SLUS99999"))
		memcpy(out, serial, 9);
	put32(out + 9, hash);
	put32(out + 13, track);
	return true;
}

bool bb_forwarder_ps1_group(uint8_t discs[][BB_FORWARDER_DISC_ID_SIZE], unsigned count, uint8_t out[32])
{
	if (!count || count > BB_FORWARDER_DISCS)
		return false;
	for (unsigned i = 1; i < count; ++i) {
		uint8_t disc[BB_FORWARDER_DISC_ID_SIZE];
		memcpy(disc, discs[i], sizeof(disc));
		unsigned pos = i;
		while (pos && memcmp(discs[pos - 1], disc, sizeof(disc)) > 0) {
			memcpy(discs[pos], discs[pos - 1], sizeof(disc));
			--pos;
		}
		memcpy(discs[pos], disc, sizeof(disc));
	}
	uint8_t key[8 + BB_FORWARDER_DISCS * BB_FORWARDER_DISC_ID_SIZE] = "BBFWPS1";
	memcpy(key + 8, discs, count * sizeof(*discs));
	return bb_forwarder_digest(key, 8 + count * sizeof(*discs), out);
}
