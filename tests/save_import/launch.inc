/* A cartridge whose cold start must see the imported battery, through the
 * same bound owner, paths and seal reader as a player launch. */
#include "battery_seal.h"
#define DROP_NAME BBP_SAVE_IMPORT_DIR "/level.sav"
#define CART_NAME "level.nes"
static unsigned char imported_bytes[8192];

static void import_seed(void)
{
	unsigned char header[16 + 16384] = {'N', 'E', 'S', 26, 1, 0, 2};
	assert(!mkdir(BBP_SAVE_IMPORT_DIR, 0700));
	FILE *f = fopen(CART_NAME, "wb");
	assert(f && fwrite(header, 1, sizeof header, f) == sizeof header && !fclose(f));
	f = fopen(DROP_NAME, "wb");
	assert(f && fwrite(imported_bytes, 1, sizeof imported_bytes, f) == sizeof imported_bytes && !fclose(f));
}

static int play_answer, import_number = 2, keep_number = 1;
static unsigned play_questions;

static int import_pick_row(const char *title, const char *msg, const char *const *rows, int n, int lit)
{
	assert(title && msg && rows && n && lit >= 0 && lit < n);
	if (!strcmp(title, "Import save") && !strcmp(old.system, "gba")) {
		assert(n == 2 && !strcmp(rows[0], "#1 Earlier save"));
		return 0;
	}
	if (!strcmp(title, "Save imported")) {
		char play[32], keep[32], text[64];
		snprintf(play, sizeof play, "Play Slot %d", import_number);
		snprintf(keep, sizeof keep, "Keep Slot %d", keep_number);
		snprintf(text, sizeof text, "Your save is in Slot %d.\n\n", import_number);
		assert(!strcmp(msg, text) && n == 2 && lit == 0);
		assert(!strcmp(rows[0], play) && !strcmp(rows[1], keep));
		play_questions++;
		return play_answer;
	}
	return n == 3 ? import_number - 1 : 0;
}

static void import_unexpected(const char *title, const char *text, bool game)
{
	(void)game;
	fprintf(stderr, "%s: %s\n", title, text);
	assert(false);
}
static const bb_slot_picker import_picker = {CART_NAME, TITLE, import_pick_row, import_unexpected};

static void check_battery_bytes(const char *path)
{
	unsigned char got[sizeof imported_bytes + 1];
	FILE *f = fopen(path, "rb");
	assert(f && fread(got, 1, sizeof got, f) == sizeof imported_bytes && !ferror(f) && !fclose(f));
	assert(!memcmp(imported_bytes, got, sizeof imported_bytes));
}

static void check_import_launch(const char *folder, const bb_slot_manifest *m)
{
	check_battery_bytes(DROP_NAME);
	char at[512], battery[600];
	unsigned n;
	uint32_t generation;
	if (!m->slot[1].generation) {
		snprintf(at, sizeof at, "%s/Slot 2", folder);
		assert(!exists(at));
		return;
	}
	assert(launch_slot(at, BBP_LAUNCH_CARD | 2, &n, &generation) == BBP_ROUTE_NEW);
	assert(!strcmp(at, folder) && n == 2 && generation == m->slot[1].generation);
	bbp_game bound = old;
	bound.progress_dir = folder;
	assert(bbp_path(battery, sizeof battery, BBP_BATTERY, &bound, 0, NULL) > 0 && strstr(battery, "/Slot 2/"));
	check_battery_bytes(battery);
	assert(battery_seal_matches(battery, imported_bytes, sizeof imported_bytes));
	imported_bytes[0] ^= 1;
	assert(!battery_seal_matches(battery, imported_bytes, sizeof imported_bytes));
	imported_bytes[0] ^= 1;
	ended();
}
