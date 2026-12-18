#include "bb_progress_files.h"
/* GBA games whose ROM file names are not plain ASCII ("Pokémon - Emerald Version (USA).gba" is in most ROM sets), on
 * a 0.9.5 card: the game moves at Setup, its launch takes the moved folder, and a rename to or from such a name after
 * the move keeps the proven folder. An ASCII game beside an unrelated accented file moves as any other.
 * Run: tests/gba_identity/run.sh (names). */
#include "../common/sd_mkdir.h"
#include "gba_cart.h"
#include "gba_saveid.h"
#include "bb_gen.h"
#include "bb_move.h"
#include "bb_paths.h"
#include "bb_progress_owner.h"
#include <stdlib.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { ROM_SIZE = 1024 * 1024 };
static unsigned char gba_header[192];
static unsigned failures;

/* Fixture creation and checks must execute even under NDEBUG. */
static void require(bool ok)
{
	if (!ok) abort();
}

int gba_legacy_choose(const char *game, const char *other, bool damaged) { (void)game; (void)other; (void)damaged; return 1; }
int gba_legacy_library(const char *path, unsigned row, gba_legacy_game *game) { (void)path; (void)row; (void)game; return 0; }

static void make_parents(const char *path)
{
	char dir[512];
	snprintf(dir, sizeof dir, "%s", path);
	for (char *p = dir + 1; *p; p++)
		if (*p == '/') { *p = 0; (void)__real_mkdir(dir, 0700); *p = '/'; }
}

static void put(const char *path, const void *data, size_t n)
{
	make_parents(path);
	FILE *f = fopen(path, "wb");
	require(f && fwrite(data, 1, n, f) == n && !fclose(f));
}

static void write_rom(const char *path, unsigned id)
{
	make_parents(path);
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	require(fd >= 0 && !ftruncate(fd, ROM_SIZE));
	unsigned char hdr[192];
	memcpy(hdr, gba_header, sizeof hdr);
	char code[5];
	snprintf(code, sizeof code, "N%03u", id);
	memcpy(hdr + 0xac, code, 4);
	unsigned sum = 0;
	for (unsigned i = 0xa0; i <= 0xbc; i++) sum += hdr[i];
	hdr[0xbd] = (unsigned char)(-sum - 0x19);
	require(pwrite(fd, hdr, sizeof hdr, 0) == (ssize_t)sizeof hdr);
	uint32_t tag = id + 7u;
	for (unsigned w = 0; w < 5; w++)
		require(pwrite(fd, &tag, sizeof tag, (off_t)((uint64_t)(ROM_SIZE - 4096) * w / 4) + 256) == (ssize_t)sizeof tag);
	require(!close(fd));
}

/* A 0.9.5 battery for the ROM at path (the identity key 0.9.5 named it by). */
static void old_battery(const char *path, char key[GBA_ID_LEN], char battery[300])
{
	require(gba_saveid_open(path, key));
	gba_saveid_close();
	bbp_game game = {.system = GBA_SYSTEM_ID, .key = key};
	bbp_path(battery, 300, BBP_BATTERY, &game, 0, NULL);
	static unsigned char bytes[8192];
	memset(bytes, 0x42, sizeof bytes);
	put(battery, bytes, sizeof bytes);
}

static int setup_move(const char *path)
{
	gba_saveid_plan_scope(true);
	int rc = gba_saveid_move_path(path);
	gba_saveid_plan_scope(false);
	bbp_session_end();
	return rc;
}

static bbp_route_result launch(const char *path, char folder[512])
{
	gba_cart_id cart;
	require(gba_cart_identify(path, &cart));
	bbp_route_result r = gba_saveid_progress_route(path, &cart, folder, 512, true);
	bbp_session_end();
	return r;
}

/* A card of its own for each case: nothing one leaves behind (an old battery, a record) bears on the next. */
static void new_card(const char *name)
{
	static char top[512];
	if (!top[0]) require(getcwd(top, sizeof top));
	char dir[600];
	snprintf(dir, sizeof dir, "%s/%s", top, name);
	require(!mkdir(dir, 0700) && !chdir(dir));
	bbg_test_reboot();
}

static void check(bool ok, const char *what)
{
	printf("%s names: %s\n", ok ? "PASS" : "FAIL", what);
	if (!ok) failures++;
}

int main(void)
{
	FILE *hf = fopen("header", "rb");
	require(hf && fread(gba_header, 1, sizeof gba_header, hf) == sizeof gba_header && !fclose(hf));
	char key[GBA_ID_LEN], battery[300], folder[512];

	/* 1. The accented name from the start: Setup moves it, the launch takes its folder. */
	new_card("accented");
	const char *emerald = "sdmc:/roms/GBA/Pok\xc3\xa9mon - Emerald Version (USA).gba";
	write_rom(emerald, 1);
	old_battery(emerald, key, battery);
	int rc = setup_move(emerald);
	bbp_route_result r = launch(emerald, folder);
	printf("names: accented from the start: Setup move %d, launch %d, folder %s\n", rc, r, folder);
	check(rc == 0 && r == BBP_ROUTE_NEW && !access(folder, F_OK), "an accented ROM name moves at Setup and launches");

	/* 2. ASCII, moved, then renamed to an accented name: the proven folder still opens, no question. */
	new_card("renamed");
	const char *plain = "sdmc:/roms/GBA/Ruby.gba", *renamed = "sdmc:/roms/GBA/Rub\xc3\xad.gba";
	write_rom(plain, 2);
	old_battery(plain, key, battery);
	rc = setup_move(plain);
	char moved[512];
	r = launch(plain, moved);
	require(rc == 0 && r == BBP_ROUTE_NEW);
	require(!rename(plain, renamed));
	r = launch(renamed, folder);
	printf("names: renamed to accented after the move: launch %d, folder %s (was %s)\n", r, folder, moved);
	check(r == BBP_ROUTE_NEW && !strcmp(folder, moved), "a moved game renamed to an accented name keeps its folder");

	/* 3. An ASCII game beside an unrelated accented loose file in saves/gba: it moves as any other. */
	new_card("beside");
	const char *sapphire = "sdmc:/roms/GBA/Sapphire.gba";
	write_rom(sapphire, 3);
	old_battery(sapphire, key, battery);
	put("sdmc:/3ds/BreadBox/saves/gba/Pok\xc3\xa9mon Pinball.sav", "x", 1);
	rc = setup_move(sapphire);
	r = launch(sapphire, folder);
	printf("names: ASCII beside an accented loose file: Setup move %d, launch %d\n", rc, r);
	check(rc == 0 && r == BBP_ROUTE_NEW, "an unrelated accented file does not hold an ASCII game");

	/* 4. A moved game renamed to an ordinary long name with a tilde: literal, not an 8.3 alias; the folder still opens. */
	new_card("tilde");
	const char *emerald2 = "sdmc:/roms/GBA/Emerald.gba", *copy = "sdmc:/roms/GBA/Emerald ~ Copy.gba";
	write_rom(emerald2, 4);
	old_battery(emerald2, key, battery);
	rc = setup_move(emerald2);
	r = launch(emerald2, moved);
	require(rc == 0 && r == BBP_ROUTE_NEW);
	require(!rename(emerald2, copy));
	r = launch(copy, folder);
	printf("names: renamed to a long name with a tilde: launch %d, folder %s (was %s)\n", r, folder, moved);
	check(r == BBP_ROUTE_NEW && !strcmp(folder, moved), "a moved game renamed to \"Emerald ~ Copy\" keeps its folder");

	new_card("chinese");
	const char *rom[] = {"sdmc:/roms/GBA/三国志.gba", "sdmc:/roms/GBA/火焰纹章.gba"};
	char dirs[2][512];
	for (int i = 0; i < 2; i++) {
		write_rom(rom[i], 5 + i);
		old_battery(rom[i], key, battery);
		FILE *f = fopen(battery, "r+b");
		require(f != NULL);
		int written = fputc(65 + i, f);
		int closed = fclose(f);
		require(written == 65 + i && !closed);
		rc = setup_move(rom[i]);
		r = launch(rom[i], dirs[i]);
		require(!rc && r == BBP_ROUTE_NEW);
	}
	bool distinct = strcmp(dirs[0], dirs[1]) != 0;
	bbg_test_reboot();
	for (int i = 1; i >= 0; i--) {
		r = launch(rom[i], folder);
		require(r == BBP_ROUTE_NEW && !strcmp(folder, dirs[i]));
		char slot[600], save[640];
		int len = bbp_progress_slot_dir(slot, sizeof slot, folder, 1);
		require(len > 0);
		snprintf(save, sizeof save, "%s/Save.sav", slot);
		FILE *f = fopen(save, "rb");
		require(f != NULL);
		int value = fgetc(f);
		int closed = fclose(f);
		require(value == 65 + i && !closed);
	}
	check(distinct, "Chinese-only titles reopen distinct batteries after restart");

	printf("names: %u failing\n", failures);
	return failures ? 1 : 0;
}
