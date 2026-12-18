#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../../core/libpcsxcore/cdriso.h"
#include "library.h"

#include "bb_forwarder_icon.h"
#include "bb_forwarder_identity.h"
#include "bb_forwarder_search.h"

static uint8_t sectors[32][2048];
static uint16_t cover[256 * 256], icon[BB_FORWARDER_ICON_PIXELS];

static void put32(uint8_t *p, uint32_t value)
{
	for (unsigned i = 0; i < 4; ++i)
		p[i] = (uint8_t)(value >> (i * 8));
}

static size_t record(uint8_t *p, char *name, uint32_t lba, uint32_t size, int dir)
{
	size_t len = strlen(name);
	p[0] = (uint8_t)(33 + len + !(len % 2));
	p[25] = dir ? 2 : 0;
	p[32] = (uint8_t)len;
	put32(p + 2, lba);
	put32(p + 10, size);
	memcpy(p + 33, name, len);
	return p[0];
}

static bool read_sector(void *unused, uint32_t index, uint8_t data[2048])
{
	(void)unused;
	if (index >= 32)
		return false;
	memcpy(data, sectors[index], 2048);
	return true;
}


static game_t shelf_game;
static const char *opened[8];
static unsigned opens;
static char open_paths[8][512];
unsigned cdrIsoMultidiskCount, cdrIsoMultidiskSelect;

const game_t *library_get(int i) { return i == 0 ? &shelf_game : NULL; }

int ISOopen(const char *path)
{
	assert(opens < 8);
	snprintf(open_paths[opens], sizeof(open_paths[opens]), "%s", path);
	opened[opens] = open_paths[opens];
	++opens;
	cdrIsoMultidiskCount = 1;
	return 0;
}
int ISOclose(void) { return 0; }
int ISOgetTN(unsigned char *tracks) { tracks[0] = tracks[1] = 1; return 0; }
int ISOgetTD(int track, unsigned char *time)
{
	time[0] = 0;
	time[1] = 2;
	time[2] = track ? 0 : 32;
	return 0;
}
int ISOreadTrack(const unsigned char *time, void *out)
{
	assert(!time[0] && time[1] == 2 && time[2] < 32);
	memset(out, 0, 2352);
	return !read_sector(NULL, time[2], (uint8_t *)out + 24);
}

static void playlist_paths(void)
{
	char path[] = "./bb-forwarder.XXXXXX";
	int fd = mkstemp(path);
	assert(fd >= 0);
	assert(!close(fd));
	char list[128];
	snprintf(list, sizeof(list), "%s.m3u", path);
	assert(!rename(path, list));
	FILE *f = fopen(list, "wb");
	assert(f);
	fputs("\xef\xbb\xbf  sdmc:/Games/First.chd |  Disc 1 \r\n"
	      " # note\r\n Second.chd|Disc 2\n"
	      "Windows\\Third.chd\n /Games/Fourth.chd \n", f);
	assert(!fclose(f));
	shelf_game.ndiscs = 1;
	shelf_game.discs[0] = list;
	uint8_t hash[32];
	assert(bb_forwarder_identity_ps1(0, list, hash, NULL));
	assert(opens == 4);
	assert(!strcmp(opened[0], "sdmc:/Games/First.chd"));
	assert(!strcmp(opened[1], "./Second.chd"));
	assert(!strcmp(opened[2], "./Windows/Third.chd"));
	assert(!strcmp(opened[3], "sdmc:/Games/Fourth.chd"));
	assert(!unlink(list));
}

static void disc_ids(void)
{
	memcpy(sectors[16], "\1CD001\1", 7);
	record(sectors[16] + 156, "R", 18, 2048, 1);
	size_t n = record(sectors[18], "SYSTEM.CNF;1", 19, 2048, 0);
	record(sectors[18] + n, "EXE", 20, 2048, 1);
	record(sectors[20], "SLUS_123.45;1", 22, 4096, 0);
	strcpy((char *)sectors[19], "BOOT = cdrom:\\EXE\\SLUS_123.45;1");
	memcpy(sectors[22], "PS-X EXE", 8);
	put32(sectors[22] + 28, 2048);
	sectors[23][100] = 104;
	uint8_t a[17], b[17];
	assert(bb_forwarder_ps1_disc(read_sector, NULL, 32, a));
	assert(!memcmp(a, "SLUS12345", 9));
	assert(!memcmp(a + 13, (uint8_t[]){32, 0, 0, 0}, 4));
	uint32_t hash = 2166136261u;
	for (unsigned s = 22; s <= 23; ++s)
		for (unsigned i = 0; i < 2048; ++i)
			hash = (hash ^ sectors[s][i]) * 16777619u;
	uint8_t expected[4];
	put32(expected, hash);
	assert(!memcmp(a + 9, expected, 4));
	memset(sectors[18], 0, 2048);
	n = record(sectors[18], "SYSTEM.CNF", 19, 2048, 0);
	record(sectors[18] + n, "EXE", 20, 2048, 1);
	memset(sectors[20], 0, 2048);
	record(sectors[20], "SLUS_123.45", 22, 4096, 0);
	assert(bb_forwarder_ps1_disc(read_sector, NULL, 32, b) && !memcmp(a, b, 17));
	record(sectors[20], "SLUS_999.99", 22, 4096, 0);
	strcpy((char *)sectors[19], "BOOT = cdrom:\\EXE\\SLUS_999.99;1");
	assert(bb_forwarder_ps1_disc(read_sector, NULL, 32, b));
	assert(!memcmp(b, (uint8_t[9]){0}, 9) && !memcmp(a + 9, b + 9, 8));

	sectors[23][100]++;
	assert(bb_forwarder_ps1_disc(read_sector, NULL, 32, b) && memcmp(a, b, 17));
	uint8_t discs[2][17], reordered[2][17], one[32], two[32];
	memcpy(discs[0], a, 17); memcpy(discs[1], b, 17);
	memcpy(reordered[0], b, 17); memcpy(reordered[1], a, 17);
	assert(bb_forwarder_ps1_group(discs, 2, one) && bb_forwarder_ps1_group(reordered, 2, two));
	assert(!memcmp(one, two, 32));
	assert(bb_forwarder_ps1_group(discs, 1, two) && memcmp(one, two, 32));
	assert(!bb_forwarder_ps1_disc(read_sector, NULL, 23, b));
	sectors[20][0] = 5;
	assert(!bb_forwarder_ps1_disc(read_sector, NULL, 32, b));

	memset(sectors[18], 0, 2048);
	record(sectors[18], "PSX.EXE", 22, 4096, 0);
	assert(bb_forwarder_ps1_disc(read_sector, NULL, 32, b));
	assert(!memcmp(b, (uint8_t[9]){0}, 9));
}

static const char *paths[] = {"sdmc:/Games/old.chd", "sdmc:/Games/moved.chd", "sdmc:/Games/copy.chd"};
static int identities;

static bool hint(void *ctx, int row, const char *path)
{
	(void)ctx;
	return !strcmp(path, paths[row]);
}

static bool identity(void *ctx, int row, uint8_t digest[32])
{
	(void)ctx;
	++identities;
	memset(digest, row ? 2 : 1, 32);
	return true;
}

static bool stop(void *ctx)
{
	int *checks = ctx;
	return ++*checks == 2;
}

static void search(void)
{
	bb_forwarder_catalog catalog = {.count = 3, .hint_matches = hint, .identity = identity};
	uint8_t arg[BB_FORWARDER_ARG_SIZE] = "BBFW\1";
	memcpy(arg + BB_FORWARDER_SYSTEM_OFFSET, "ps1", 4);
	memset(arg + BB_FORWARDER_ID_OFFSET, 2, 32);
	char *path = (char *)arg + BB_FORWARDER_PATH_OFFSET;
	sprintf(path, "sdmc:/Games/old.chd");
	identities = 0;
	assert(bb_forwarder_find(&catalog, arg, true) == 1); // old path now holds another game: the first verified match
	assert(identities == 2);                             // the hint's row, then row 1: no more hashing after a match
	assert(bb_forwarder_find(&catalog, arg, false) == BB_FW_SEARCH_MISSING); // hint only: no other game is checked
	sprintf(path, "sdmc:/Games/copy.chd");
	identities = 0;
	assert(bb_forwarder_find(&catalog, arg, false) == 2 && identities == 1); // a verified hint needs nothing else
	sprintf(path, "sdmc:/Elsewhere/unlisted.chd");
	assert(bb_forwarder_find(&catalog, arg, true) == 1); // only shelf entries can match
	int checks = 0;
	catalog.ctx = &checks;
	catalog.canceled = stop;
	assert(bb_forwarder_find(&catalog, arg, true) == BB_FW_SEARCH_CANCELED);
	catalog.canceled = NULL;
	arg[4] = 2;
	assert(bb_forwarder_find(&catalog, arg, true) == BB_FW_SEARCH_MISSING);
	arg[4] = 1;
	memset(arg + BB_FORWARDER_ID_OFFSET, 3, 32);
	assert(bb_forwarder_find(&catalog, arg, true) == BB_FW_SEARCH_MISSING);
}

static void cover_pixels(void)
{
	for (unsigned tile = 0; tile < 32 * 32; ++tile)
		for (unsigned i = 0; i < 64; ++i)
			cover[tile * 64 + i] = (uint16_t)(tile / 32 * 8 + ((i >> 1) & 1) +
				((i >> 2) & 2) + ((i >> 3) & 4));
	assert(bb_forwarder_cover_pixels(cover, 40, 100, icon));
	assert(icon[0] == 1 && icon[47] == 1);
	assert(icon[47 * 48] == 98 && icon[48 * 48 - 1] == 98);
	assert(!bb_forwarder_cover_pixels(cover, 0, 256, icon));
	assert(!bb_forwarder_cover_pixels(cover, 256, 257, icon));
}

int main(void)
{
	disc_ids();
	playlist_paths();
	search();
	cover_pixels();
}
