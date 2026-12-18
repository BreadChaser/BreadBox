#include <string.h>

#if defined(__3DS__) && !defined(BB_FORWARDER_OVERLAY_BUILD)
#include <mbedtls/sha256.h>
#elif defined(BB_FORWARDER_OVERLAY_BUILD)
#include "forwarder_context.h"
#else
#include <openssl/evp.h>
#endif

#include "bb_forwarder_tx.h"
#if !defined(__3DS__) || defined(BB_FORWARDER_OVERLAY_BUILD)
#include "forwarder_banner.h"
#endif
#include "bb_forwarder_internal.h"
#include "cold_code.h"

#ifdef __3DS__
BB_MENU_OBJECT_TEXT_CONST;
#endif

unsigned bb_forwarder_failed_at;

bool bb_forwarder_digest(const void *data, size_t size, uint8_t hash[32])
{
#ifdef BB_FORWARDER_OVERLAY_BUILD
	return bb_forwarder_io->digest(data, size, hash);
#elif defined(__3DS__)
	return mbedtls_sha256_ret(data, size, hash, 0) == 0;
#else
	unsigned bytes = 0;
	return EVP_Digest(data, size, hash, &bytes, EVP_sha256(), NULL) == 1 && bytes == 32;
#endif
}

#if !defined(__3DS__) || defined(BB_FORWARDER_OVERLAY_BUILD)
// Fixed single-index CIA layout emitted by the forwarder-template build.
enum {
	CIA_HEADER_SIZE = 0x2020, CERT = 0x2040, TICKET = 0x2a40, TMD = 0x2dc0,
	CONTENT = 0x3900, CERT_SIZE = 0xa00, TICKET_SIZE = 0x350, TMD_SIZE = 0xb34,
	TICKET_ID = 0x1d0, TICKET_TITLE_ID = 0x1dc, TICKET_KEY = 0x1bf,
	TMD_TITLE_ID = 0x18c, TMD_VERSION = 0x1dc, TMD_INFO_HASH = 0x1e4, TMD_INFO = 0x204,
	TMD_INFO_SIZE = 64 * 0x24, TMD_CHUNK = TMD_INFO + TMD_INFO_SIZE,
	TMD_CHUNK_SIZE = 0x30, HASH_SIZE = 32,
	NCCH_UNIT = 0x200, EXHEADER = 0x200, EXHEADER_SIZE = 0x400,
	EXHEADER_ACCESS = 0x400, EXHEADER_ACCESS_PROGRAM_ID = 0x600,
	EXEFS = 0x2a00, EXEFS_HEADER_SIZE = 0x200, LOGO = 0xa00, LOGO_SIZE = 0x2000,
	SMDH_SIZE = 0x36c0, META_HEADER_SIZE = 0x400, META_SIZE = META_HEADER_SIZE + SMDH_SIZE,
};

typedef struct {
	size_t content_size, meta, code, icon, arg, banner, banner_size;
} template_layout;

static uint64_t get_le(const uint8_t *p, unsigned size)
{
	uint64_t value = 0;
	while (size)
		value = value << 8 | p[--size];
	return value;
}

static uint64_t get_be(const uint8_t *p, unsigned size)
{
	uint64_t value = 0;
	for (unsigned i = 0; i < size; ++i)
		value = value << 8 | p[i];
	return value;
}

static void put_le(uint8_t *p, uint64_t value, unsigned size)
{
	for (unsigned i = 0; i < size; ++i) {
		p[i] = (uint8_t)value;
		value >>= 8;
	}
}

static void put_be(uint8_t *p, uint64_t value, unsigned size)
{
	while (size) {
		p[--size] = (uint8_t)value;
		value >>= 8;
	}
}

static bool is_zero(const uint8_t *p, size_t size)
{
	while (size--)
		if (*p++)
			return false;
	return true;
}

static bool title_id_valid(uint64_t id)
{
	return (id & 0xff) == 0 && id >= BB_FORWARDER_TITLE_FIRST &&
		id < BB_FORWARDER_TITLE_FIRST + BB_FORWARDER_TITLE_SLOTS * UINT64_C(0x100);
}

uint64_t bb_forwarder_title_id(const uint8_t identity[BB_FORWARDER_ID_SIZE],
	const bb_forwarder_slot slots[BB_FORWARDER_TITLE_SLOTS])
{
	if (!identity || !slots || is_zero(identity, BB_FORWARDER_ID_SIZE))
		return 0;

	unsigned slot = (unsigned)get_le(identity, 2) % BB_FORWARDER_TITLE_SLOTS;
	int first_free = -1, owned = -1;
	for (unsigned i = 0; i < BB_FORWARDER_TITLE_SLOTS; ++i) {
		switch (slots[slot]) {
		case BB_FORWARDER_SLOT_FREE:
			if (first_free < 0)
				first_free = (int)slot;
			break;
		case BB_FORWARDER_SLOT_OCCUPIED:
			break;
		case BB_FORWARDER_SLOT_OWNED:
			if (owned >= 0)
				return 0;
			owned = (int)slot;
			break;
		default:
			return 0;
		}
		slot = (slot + 1) % BB_FORWARDER_TITLE_SLOTS;
	}
	int chosen = owned >= 0 ? owned : first_free;
	return chosen < 0 ? 0 : BB_FORWARDER_TITLE_FIRST + (uint64_t)chosen * 0x100;
}


static bool hash_ok(const uint8_t *data, size_t size, const uint8_t *expected)
{
	uint8_t hash[HASH_SIZE];
	return bb_forwarder_digest(data, size, hash) && !memcmp(hash, expected, HASH_SIZE);
}

static bool certs_valid(const uint8_t *cert)
{
	return get_be(cert, 4) == 0x10003 && !memcmp(cert + 0x240, "Root", 5) &&
		get_be(cert + 0x280, 4) == 1 && !memcmp(cert + 0x284, "CA00000003", 11) &&
		get_be(cert + 0x400, 4) == 0x10004 &&
		!memcmp(cert + 0x540, "Root-CA00000003", 16) &&
		get_be(cert + 0x580, 4) == 1 && !memcmp(cert + 0x584, "XS0000000c", 11) &&
		get_be(cert + 0x700, 4) == 0x10004 &&
		!memcmp(cert + 0x840, "Root-CA00000003", 16) &&
		get_be(cert + 0x880, 4) == 1 && !memcmp(cert + 0x884, "CP0000000b", 11);
}

static bool ticket_valid(const uint8_t *ticket)
{
	static const uint8_t rights[] = {
		0,1,0,0x14, 0,0,0,0xac, 0,0,0,0x14, 0,1,0,0x14, 0,0,0,0,
		0,0,0,0x28, 0,0,0,1, 0,0,0,0x84, 0,0,0,0x84, 0,3,0,0, 0,0,0,0, 1,
	};
	return get_be(ticket, 4) == 0x10004 && is_zero(ticket + 0x104, 0x3c) &&
		!memcmp(ticket + 0x140, "Root-CA00000003-XS0000000c", 27) &&
		is_zero(ticket + 0x15b, 0x61) && get_be(ticket + 0x1be, 1) == 0 &&
		get_be(ticket + 0x1bc, 2) == 0x100 &&
		is_zero(ticket + 0x1cf, 1) && is_zero(ticket + 0x1d8, 4) &&
		get_be(ticket + TICKET_TITLE_ID, 8) == BB_FORWARDER_TITLE_FIRST &&
		get_be(ticket + 0x1e4, 4) == 1 && is_zero(ticket + 0x1e8, 0xbc) &&
		!memcmp(ticket + 0x2a4, rights, sizeof(rights)) &&
		is_zero(ticket + 0x2a4 + sizeof(rights), TICKET_SIZE - 0x2a4 - sizeof(rights));
}

static bool tmd_valid(const uint8_t *tmd, const uint8_t *ncch, size_t size)
{
	const uint8_t *chunk = tmd + TMD_CHUNK;
	return get_be(tmd, 4) == 0x10004 && is_zero(tmd + 0x104, 0x3c) &&
		!memcmp(tmd + 0x140, "Root-CA00000003-CP0000000b", 27) &&
		is_zero(tmd + 0x15b, 0x25) && get_be(tmd + 0x180, 4) == 0x01000000 &&
		is_zero(tmd + 0x184, 8) &&
		get_be(tmd + TMD_TITLE_ID, 8) == BB_FORWARDER_TITLE_FIRST &&
		get_be(tmd + 0x194, 4) == 0x40 && is_zero(tmd + 0x198, 0x44) &&
		get_be(tmd + 0x1dc, 8) == UINT64_C(0x0001000100000000) &&
		get_be(tmd + TMD_INFO, 4) == 1 &&
		is_zero(tmd + TMD_INFO + 0x24, TMD_INFO_SIZE - 0x24) &&
		is_zero(chunk + 4, 4) && get_be(chunk + 8, 8) == size &&
		hash_ok(ncch, size, chunk + 16) &&
		hash_ok(chunk, TMD_CHUNK_SIZE, tmd + TMD_INFO + 4) &&
		hash_ok(tmd + TMD_INFO, TMD_INFO_SIZE, tmd + TMD_INFO_HASH);
}

static bool ncch_valid(const uint8_t *ncch, size_t size, unsigned old_mib)
{
	const uint8_t *ex = ncch + EXHEADER;
	return size >= EXEFS + EXEFS_HEADER_SIZE && !(size % NCCH_UNIT) &&
		!memcmp(ncch + 0x100, "NCCH", 4) && get_le(ncch + 0x104, 4) == size / NCCH_UNIT &&
		get_le(ncch + 0x108, 8) == BB_FORWARDER_TITLE_FIRST &&
		get_le(ncch + 0x112, 2) == 2 && is_zero(ncch + 0x114, 4) &&
		get_le(ncch + 0x118, 8) == BB_FORWARDER_TITLE_FIRST &&
		!memcmp(ncch + 0x150, "CTR-P-BBFW", 11) && get_le(ncch + 0x180, 4) == EXHEADER_SIZE &&
		!memcmp(ncch + 0x188, "\0\0\0\0\1\2\0\7", 8) && is_zero(ncch + 0x190, 8) &&
		get_le(ncch + 0x198, 4) == LOGO / NCCH_UNIT &&
		get_le(ncch + 0x19c, 4) == LOGO_SIZE / NCCH_UNIT &&
		get_le(ncch + 0x1a0, 4) == EXEFS / NCCH_UNIT &&
		get_le(ncch + 0x1a4, 4) == (size - EXEFS) / NCCH_UNIT &&
		get_le(ncch + 0x1a8, 4) == 1 && is_zero(ncch + 0x1ac, 0x14) &&
		is_zero(ncch + 0x1e0, HASH_SIZE) && ex[0xd] == 2 &&
		is_zero(ex + 0x1c0, 8) && get_le(ex + 0x1c8, 8) == BB_FORWARDER_TITLE_FIRST &&
		get_le(ex + 0x200, 8) == BB_FORWARDER_TITLE_FIRST &&
		// Match the packaged mode before AM import. Reject legacy and out-of-range priority stubs.
		(old_mib == 64 || old_mib == 80) && ex[0x20c] == 3 && ex[0x20d] == 1 &&
		ex[0x20e] == (old_mib == 80 ? 0x34 : 0x04) && ex[0x20f] == 0x30 &&
		ex[0x60c] == 3 && ex[0x60d] == 1 && ex[0x60e] == (ex[0x20e] | 1) && ex[0x60f] == 0x18 &&
		get_le(ex + EXHEADER_ACCESS_PROGRAM_ID, 8) == BB_FORWARDER_TITLE_FIRST &&
		hash_ok(ncch + LOGO, LOGO_SIZE, ncch + 0x130) &&
		hash_ok(ex, EXHEADER_SIZE, ncch + 0x160) &&
		hash_ok(ncch + EXEFS, EXEFS_HEADER_SIZE, ncch + 0x1c0);
}

static size_t align_up(size_t size, size_t alignment)
{
	return (size + alignment - 1) & ~(alignment - 1);
}

static bool slot_offset(const uint8_t *code, size_t size, size_t *arg_offset)
{
	if (size < BB_FORWARDER_SLOT_MARKER_SIZE + BB_FORWARDER_ARG_SIZE)
		return false;
	size_t found = 0;
	for (size_t i = 0; i <= size - BB_FORWARDER_SLOT_MARKER_SIZE; ++i) {
		if (memcmp(code + i, BB_FORWARDER_SLOT_MARKER, BB_FORWARDER_SLOT_MARKER_SIZE))
			continue;
		if (found || size - i < BB_FORWARDER_SLOT_MARKER_SIZE + BB_FORWARDER_ARG_SIZE)
			return false;
		found = i + BB_FORWARDER_SLOT_MARKER_SIZE;
	}
	if (!found || !is_zero(code + found, BB_FORWARDER_ARG_SIZE))
		return false;
	*arg_offset = found;
	return true;
}

static bool exefs_valid(const uint8_t *ncch, template_layout *layout)
{
	static const char names[][8] = { ".code", "banner", "icon" };
	const uint8_t *header = ncch + EXEFS;
	const uint8_t *data = header + EXEFS_HEADER_SIZE;
	size_t data_size = layout->content_size - EXEFS - EXEFS_HEADER_SIZE;
	size_t offset = 0;
	for (unsigned i = 0; i < 3; ++i) {
		const uint8_t *entry = header + 0x10 * i;
		size_t size = (size_t)get_le(entry + 12, 4);
		// Bound size before rounding. CIA size is capped by the caller.
		if (memcmp(entry, names[i], 8) || get_le(entry + 8, 4) != offset ||
		    !size || size > data_size - offset ||
		    !hash_ok(data + offset, size, header + 0x1e0 - HASH_SIZE * i))
			return false;
		if (!i) {
			size_t slot;
			if (!slot_offset(data, size, &slot))
				return false;
			layout->code = size;
			layout->arg = EXEFS + EXEFS_HEADER_SIZE + slot;
		}
		if (i == 1) {
			if (size < 0x88 || memcmp(data + offset, "CBMD", 4))
				return false;
			layout->banner = EXEFS + EXEFS_HEADER_SIZE + offset;
			layout->banner_size = size;
		}
		if (i == 2) {
			if (size != SMDH_SIZE || memcmp(data + offset, "SMDH\0\0\0\0", 8))
				return false;
			layout->icon = EXEFS + EXEFS_HEADER_SIZE + offset;
		}
		size_t end = offset + size;
		offset = align_up(end, NCCH_UNIT);
		if (offset > data_size || !is_zero(data + end, offset - end))
			return false;
	}
	return offset == data_size && is_zero(header + 0x30, 0x170);
}

static bool template_valid(const uint8_t *cia, size_t size, unsigned old_mib, template_layout *layout)
{
	if (!cia || size < CONTENT + EXEFS + EXEFS_HEADER_SIZE + META_SIZE ||
	    size > BB_FORWARDER_CIA_MAX ||
	    get_le(cia, 4) != CIA_HEADER_SIZE || !is_zero(cia + 4, 4) ||
	    get_le(cia + 8, 4) != CERT_SIZE || get_le(cia + 0xc, 4) != TICKET_SIZE ||
	    get_le(cia + 0x10, 4) != TMD_SIZE || get_le(cia + 0x14, 4) != META_SIZE ||
	    cia[0x20] != 0x80 || !is_zero(cia + 0x21, CERT - 0x21))
		return false;

	layout->content_size = size - CONTENT - META_SIZE;
	layout->meta = CONTENT + layout->content_size;
	const uint8_t *ncch = cia + CONTENT;
	const uint8_t *meta = cia + layout->meta;
	return get_le(cia + 0x18, 8) == layout->content_size &&
		is_zero(cia + TICKET + TICKET_SIZE, TMD - TICKET - TICKET_SIZE) &&
		is_zero(cia + TMD + TMD_SIZE, CONTENT - TMD - TMD_SIZE) &&
		certs_valid(cia + CERT) && ticket_valid(cia + TICKET) &&
		ncch_valid(ncch, layout->content_size, old_mib) &&
		tmd_valid(cia + TMD, ncch, layout->content_size) && exefs_valid(ncch, layout) &&
		!memcmp(meta, ncch + EXHEADER + 0x40, 0x180) && is_zero(meta + 0x180, 0x180) &&
		!memcmp(meta + 0x300, ncch + EXHEADER + 0x208, 4) && is_zero(meta + 0x304, 0xfc) &&
		!memcmp(meta + META_HEADER_SIZE, ncch + layout->icon, SMDH_SIZE);
}

// Combining marks that would be left without their letter at a cut.
static bool combining(uint32_t c)
{
	return (c >= 0x300 && c <= 0x36f) || (c >= 0x1ab0 && c <= 0x1aff) ||
	       (c >= 0x1dc0 && c <= 0x1dff) || (c >= 0x20d0 && c <= 0x20ff) ||
	       c == 0x3099 || c == 0x309a || (c >= 0xfe20 && c <= 0xfe2f);
}

// UTF-16LE into a NUL-terminated field of units. A longer title is cut on a
// character boundary: never inside a surrogate pair, never between a letter
// and its combining marks.
static bool encode_title(uint8_t *out, size_t units, const char *text)
{
	if (!text || !*text)
		return false;
	const uint8_t *p = (const uint8_t *)text;
	size_t used = 0, letter = 0;
	while (*p) {
		uint32_t scalar;
		if (!bb_forwarder_utf8_next(&p, &scalar) || scalar < 0x20 || scalar == 0x7f)
			return false;
		size_t needed = scalar <= 0xffff ? 1 : 2;
		if (!combining(scalar))
			letter = used;
		if (needed >= units - used) {
			if (combining(scalar))
				used = letter;
			memset(out + 2 * used, 0, 2 * (units - used));
			return used > 0;
		}
		if (needed == 2) {
			scalar -= 0x10000;
			put_le(out + 2 * used++, 0xd800 | (scalar >> 10), 2);
			scalar = 0xdc00 | (scalar & 0x3ff);
		}
		put_le(out + 2 * used++, scalar, 2);
	}
	return true;
}

static uint16_t small_pixel(const uint16_t *p)
{
	uint16_t pixels[] = { p[0], p[1], p[BB_FORWARDER_ICON_WIDTH], p[BB_FORWARDER_ICON_WIDTH + 1] };
	unsigned r = 0, g = 0, b = 0;
	for (unsigned i = 0; i < 4; ++i) {
		r += pixels[i] >> 11;
		g += pixels[i] >> 5 & 63;
		b += pixels[i] & 31;
	}
	return (uint16_t)(((r + 2) / 4) << 11 | ((g + 2) / 4) << 5 | ((b + 2) / 4));
}

static void write_smdh(uint8_t *icon, const uint8_t title[0x200], const uint16_t *pixels)
{
	memset(icon, 0, SMDH_SIZE);
	memcpy(icon, "SMDH", 4);
	for (unsigned lang = 0; lang < 12; ++lang)
		memcpy(icon + 8 + lang * 0x200, title, 0x200);
	put_le(icon + 0x2018, 0x7fffffff, 4); // Region free
	put_le(icon + 0x2028, 1, 4);          // Visible on HOME Menu
	for (unsigned y = 0; y < 48; ++y)
		for (unsigned x = 0; x < 48; ++x)
			put_le(icon + 0x24c0 + 2 * bb_forwarder_tile_index(x, y, 48), pixels[y * 48 + x], 2);
	for (unsigned y = 0; y < 24; ++y)
		for (unsigned x = 0; x < 24; ++x)
			put_le(icon + 0x2040 + 2 * bb_forwarder_tile_index(x, y, 24), small_pixel(pixels + y * 96 + x * 2), 2);
}

static void write_title_ids(uint8_t *cia, uint64_t id)
{
	uint8_t *ticket = cia + TICKET;
	uint8_t *tmd = cia + TMD;
	uint8_t *ncch = cia + CONTENT;
	uint8_t *ex = ncch + EXHEADER;
	put_be(ticket + TICKET_ID, id, 8);
	put_be(ticket + TICKET_TITLE_ID, id, 8);
	memset(ticket + TICKET_KEY, 0, 16); // Unused for unencrypted content
	put_be(tmd + TMD_TITLE_ID, id, 8);
	put_le(ncch + 0x108, id, 8);
	put_le(ncch + 0x118, id, 8);
	put_le(ex + 0x1c8, id, 8);
	put_le(ex + 0x200, id, 8);
	put_le(ex + EXHEADER_ACCESS_PROGRAM_ID, id, 8);

	// Modified signed regions use placeholders. The original certificate chain
	// stays intact and installation requires custom firmware signature patches.
	memset(ticket + 4, 0xff, 0x100);
	memset(tmd + 4, 0xff, 0x100);
	memset(ncch, 0xff, 0x100);
	memset(ex + EXHEADER_ACCESS, 0xff, 0x100);
}

static bool refresh_hashes(uint8_t *cia, const template_layout *layout,
			   const bb_forwarder_spec *spec)
{
	uint8_t *ncch = cia + CONTENT;
	uint8_t *exefs = ncch + EXEFS;
	uint8_t *tmd = cia + TMD;
	uint8_t *chunk = tmd + TMD_CHUNK;
	if (!bb_forwarder_digest(ncch + EXHEADER, EXHEADER_SIZE, ncch + 0x160) ||
	    !bb_forwarder_digest(exefs + EXEFS_HEADER_SIZE, layout->code, exefs + 0x1e0) ||
	    (spec->banner && !bb_forwarder_digest(ncch + layout->banner, layout->banner_size, exefs + 0x1c0)) ||
	    !bb_forwarder_digest(ncch + layout->icon, SMDH_SIZE, exefs + 0x1a0) ||
	    !bb_forwarder_digest(exefs, EXEFS_HEADER_SIZE, ncch + 0x1c0) ||
	    !bb_forwarder_digest(ncch, layout->content_size, chunk + 16))
		return false;

	// Updating the same title with new bytes gets a new content ID.
	uint32_t generation = spec->version ? spec->version - 1u : 0u;
	put_be(chunk, get_be(chunk + 16, 4) ^ generation, 4);
	if (spec->previous_content_id && !memcmp(chunk, spec->previous_content_id, 4))
		chunk[3] ^= 1;
	return bb_forwarder_digest(chunk, TMD_CHUNK_SIZE, tmd + TMD_INFO + 4) &&
		bb_forwarder_digest(tmd + TMD_INFO, TMD_INFO_SIZE, tmd + TMD_INFO_HASH);
}

bool bb_forwarder_pack(uint8_t *cia, size_t size, const bb_forwarder_spec *spec)
{
	template_layout layout = {0};
	uint8_t title[0x200] = {0};
	bb_forwarder_failed_at = BB_FW_AT_PACK_TITLE;
	if (!spec || !title_id_valid(spec->title_id) || !spec->icon ||
	    spec->icon_pixels != BB_FORWARDER_ICON_PIXELS ||
	    !bb_forwarder_arg_valid(spec->arg, spec->arg_size) ||
	    !encode_title(title, 64, spec->short_title) ||
	    !encode_title(title + 0x80, 128, spec->long_title) ||
	    !encode_title(title + 0x180, 64, spec->publisher))
		return false;
	bb_forwarder_failed_at = BB_FW_AT_PACK_TEMPLATE;
	if (!template_valid(cia, size, spec->old_mib, &layout))
		return false;

	uint8_t *ncch = cia + CONTENT;
	uint8_t *icon = ncch + layout.icon;
	bb_forwarder_failed_at = BB_FW_AT_PACK_BANNER;
	if (spec->banner && !bb_forwarder_banner_patch(ncch + layout.banner, layout.banner_size, spec->banner))
		return false;
	bb_forwarder_failed_at = BB_FW_AT_PACK_HASH;
	write_title_ids(cia, spec->title_id);
	if (spec->version) {
		put_be(cia + TMD + TMD_VERSION, spec->version, 2);
		put_be(cia + TICKET + 0x1e6, spec->version, 2);
	}
	memcpy(ncch + layout.arg, spec->arg, BB_FORWARDER_ARG_SIZE);
	write_smdh(icon, title, spec->icon);
	memcpy(cia + layout.meta + META_HEADER_SIZE, icon, SMDH_SIZE);
	if (!refresh_hashes(cia, &layout, spec))
		return false;
	bb_forwarder_failed_at = BB_FW_AT_NONE;
	return true;
}

void bb_forwarder_packed_content(const uint8_t *cia, bb_forwarder_content *out)
{
	memcpy(out->code_hash, cia + CONTENT + EXEFS + 0x1e0, sizeof(out->code_hash));
	memcpy(out->content_id, cia + TMD + TMD_CHUNK, sizeof(out->content_id));
}

#endif
