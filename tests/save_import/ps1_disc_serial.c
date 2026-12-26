/* Host regression for ps1_slot_disc_identity in systems/ps1/ps1_forwarder_ports.c:
 * exercises ISO9660 SYSTEM.CNF parsing on .iso (2048-byte), raw .bin (2352-byte Mode 2),
 * .m3u playlists, cached .id fast path (zero disc opens), and fail-closed error cases. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "boxart.h"
#include "library.h"
#include "ps1_playlist.h"
#include "ps1_progress_paths.h"
#include "../../core/libpcsxcore/cdriso.h"

unsigned int cdrIsoMultidiskCount = 7;
unsigned int cdrIsoMultidiskSelect = 3;

static const char *stub_id_serial = "";
static bool stub_id_ok = true;
static int iso_opens, iso_closes;
static const uint8_t *active_disc;
static uint32_t active_sectors;
static bool active_raw_mode2;
static const char *m3u_target;
static bool m3u_ok;

static uint8_t disc_iso[24][2048];
static uint8_t disc_bad_exe[24][2048];
static uint8_t disc_placeholder[24][2048];
static uint8_t disc_no_cnf[24][2048];
static uint8_t disc_corrupt[24][2048];

static void put_le32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
	p[3] = (uint8_t)(v >> 24);
}

static size_t put_dirent(uint8_t *p, const char *name, uint32_t lba, uint32_t size, uint8_t flags)
{
	size_t n = strlen(name);
	size_t len = 33 + n + ((n & 1) ? 0 : 1);
	p[0] = (uint8_t)len;
	put_le32(p + 2, lba);
	put_le32(p + 10, size);
	p[25] = flags;
	p[32] = (uint8_t)n;
	memcpy(p + 33, name, n);
	return len;
}

static void build_disc(uint8_t img[24][2048], const char *cnf, const char *entry)
{
	memset(img, 0, 24 * 2048);
	img[16][0] = 1;
	memcpy(img[16] + 1, "CD001\1", 6);
	put_dirent(img[16] + 156, "\0", 18, 2048, 2);
	img[16][156] = 34;
	if (entry) {
		size_t cnf_len = cnf ? (uint32_t)strlen(cnf) : 0;
		put_dirent(img[18], entry, 19, (uint32_t)cnf_len, 0);
		if (cnf) memcpy(img[19], cnf, cnf_len);
	}
}

const game_t *library_get(int row) { (void)row; return NULL; }

bool ps1_settings_identity(const char *path, const char *base, char *name, size_t cap, char serial[10])
{
	(void)path; (void)base;
	if (!stub_id_ok) return false;
	snprintf(name, cap, "bb-rc-imp-ps1");
	snprintf(serial, 10, "%s", stub_id_serial);
	return true;
}

bool ps1_list_each(const char *list, bool (*visit)(const char *, void *), void *ctx)
{
	(void)list;
	if (!m3u_ok || !m3u_target) return false;
	return visit(m3u_target, ctx);
}

bool boxart_serial_from_cnf(const char *cnf, char out[10])
{
	const char *p = strstr(cnf, "BOOT");
	if (!p) return false;
	p = strchr(p, '=');
	if (!p) return false;
	p++;
	while (*p == ' ' || *p == '\t') p++;
	const char *end = p;
	while (*end && *end != '\r' && *end != '\n' && *end != ';') end++;
	const char *leaf = p;
	for (const char *c = p; c < end; c++)
		if (*c == '\\' || *c == '/' || *c == ':') leaf = c + 1;
	int n = 0;
	for (const char *c = leaf; c < end && n < 9; c++) {
		if (*c == '_' || *c == '-' || *c == '.') continue;
		out[n++] = *c;
	}
	out[n] = 0;
	return n == 9;
}

int ISOopen(const char *fname)
{
	iso_opens++;
	active_raw_mode2 = false;
	active_sectors = 24;
	if (!strcmp(fname, "game.iso")) active_disc = &disc_iso[0][0];
	else if (!strcmp(fname, "game.bin")) { active_disc = &disc_iso[0][0]; active_raw_mode2 = true; }
	else if (!strcmp(fname, "psxexe.iso")) active_disc = &disc_bad_exe[0][0];
	else if (!strcmp(fname, "placeholder.iso")) active_disc = &disc_placeholder[0][0];
	else if (!strcmp(fname, "nocnf.iso")) active_disc = &disc_no_cnf[0][0];
	else if (!strcmp(fname, "corrupt.iso")) active_disc = &disc_corrupt[0][0];
	else return -1;
	return 0;
}

int ISOclose(void) { iso_closes++; active_disc = NULL; return 0; }
int ISOgetTN(unsigned char *b) { b[0] = 1; b[1] = 1; return 0; }

int ISOgetTD(int track, unsigned char *b)
{
	uint32_t lba = track == 1 ? 150 : 150 + active_sectors;
	b[0] = (uint8_t)(lba / 4500);
	b[1] = (uint8_t)(lba / 75 % 60);
	b[2] = (uint8_t)(lba % 75);
	return 0;
}

int ISOreadTrack(const unsigned char *time, void *buf)
{
	uint32_t lba = ((uint32_t)time[0] * 60 + time[1]) * 75 + time[2] - 150;
	if (!active_disc || lba >= active_sectors) return -1;
	uint8_t *raw = buf;
	memset(raw, 0, 2352);
	if (active_raw_mode2) {
		raw[0] = 0; memset(raw + 1, 0xff, 10); raw[11] = 0; raw[15] = 2;
		memcpy(raw + 24, active_disc + (size_t)lba * 2048, 2048);
	} else {
		raw[0] = 0; memset(raw + 1, 0xff, 10); raw[11] = 0; raw[15] = 1;
		memcpy(raw + 16, active_disc + (size_t)lba * 2048, 2048);
	}
	return 0;
}

int main(void)
{
	build_disc(disc_iso, "BOOT = cdrom:\\BBPS_917.44;1\r\nTCB = 4\r\n", "SYSTEM.CNF;1");
	build_disc(disc_bad_exe, "BOOT = cdrom:\\PSX.EXE;1\r\n", "SYSTEM.CNF;1");
	build_disc(disc_placeholder, "BOOT = cdrom:\\SLUS_999.99;1\r\n", "SYSTEM.CNF;1");
	build_disc(disc_no_cnf, NULL, NULL);
	memset(disc_corrupt, 0xaa, sizeof disc_corrupt);

	char name[64], serial[10];

	/* 1. Never-played .iso resolves serial directly from SYSTEM.CNF without .id. */
	memset(serial, 0, sizeof serial);
	assert(ps1_slot_disc_identity("game.iso", NULL, name, sizeof name, serial));
	assert(!strcmp(name, "bb-rc-imp-ps1") && !strcmp(serial, "BBPS91744"));
	assert(cdrIsoMultidiskSelect == 3 && cdrIsoMultidiskCount == 7 && iso_opens == iso_closes);

	/* 2. Raw 2352-byte Mode 2 Form 1 .bin works cleanly. */
	memset(serial, 0, sizeof serial);
	assert(ps1_slot_disc_identity("game.bin", NULL, name, sizeof name, serial));
	assert(!strcmp(serial, "BBPS91744") && iso_opens == iso_closes);

	/* 3. .m3u playlist follows first disc entry. */
	m3u_ok = true; m3u_target = "game.iso";
	memset(serial, 0, sizeof serial);
	assert(ps1_slot_disc_identity("multi.m3u", NULL, name, sizeof name, serial));
	assert(!strcmp(serial, "BBPS91744") && iso_opens == iso_closes);

	/* 4. Already-played game with .id serial skips disc I/O completely. */
	int opens_before = iso_opens;
	stub_id_serial = "SLUS00594";
	assert(ps1_slot_disc_identity("missing.iso", NULL, name, sizeof name, serial));
	assert(!strcmp(serial, "SLUS00594") && iso_opens == opens_before);

	/* 5. Fail-closed cases: missing disc, PSX.EXE, SLUS99999, no SYSTEM.CNF, corrupt, nested .m3u, failed settings id. */
	stub_id_serial = "";
	assert(!ps1_slot_disc_identity("missing.iso", NULL, name, sizeof name, serial));
	assert(!ps1_slot_disc_identity("psxexe.iso", NULL, name, sizeof name, serial));
	assert(!ps1_slot_disc_identity("placeholder.iso", NULL, name, sizeof name, serial));
	assert(!ps1_slot_disc_identity("nocnf.iso", NULL, name, sizeof name, serial));
	assert(!ps1_slot_disc_identity("corrupt.iso", NULL, name, sizeof name, serial));
	m3u_target = "nested.m3u";
	assert(!ps1_slot_disc_identity("multi.m3u", NULL, name, sizeof name, serial));
	m3u_ok = false;
	assert(!ps1_slot_disc_identity("multi.m3u", NULL, name, sizeof name, serial));
	stub_id_ok = false;
	assert(!ps1_slot_disc_identity("game.iso", NULL, name, sizeof name, serial));
	assert(cdrIsoMultidiskSelect == 3 && cdrIsoMultidiskCount == 7 && iso_opens == iso_closes);

	puts("ps1_disc_serial: iso, raw mode2 bin, m3u, cached id fast-path, and fail-closed cases PASS");
	return 0;
}
