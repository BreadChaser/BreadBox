/* A cartridge whose cold start must see the imported battery, through the
 * same bound owner, paths and seal reader as a player launch. */
#include "battery_seal.h"
#define DROP_NAME BBP_SAVE_IMPORT_DIR "/level.sav"
#define CART_NAME "level.nes"
static unsigned char imported_bytes[8192];

static void import_seed(void)
{
	unsigned char header[16 + 16384] = {'N', 'E', 'S', 26, 1, 0, 2};
	(void)mkdir(BB_PROGRESS_ROOT, 0700);
	(void)mkdir(BBP_SAVE_IMPORT_DIR, 0700);
	FILE *f = fopen(CART_NAME, "wb");
	assert(f && fwrite(header, 1, sizeof header, f) == sizeof header && !fclose(f));
	f = fopen(DROP_NAME, "wb");
	assert(f && fwrite(imported_bytes, 1, sizeof imported_bytes, f) == sizeof imported_bytes && !fclose(f));
}

static int play_answer, import_number = 2, keep_number = 1;
static unsigned play_questions, imported_alerts;

static int import_choose_row(const char *title, const char *eyebrow, const char *empty_msg,
	const bb_slot_pick_item *items, int count, int initial)
{
	assert(title && eyebrow && empty_msg && items && count > 0 && initial == 0);
	assert(!strcmp(title, "Found saves"));
	if (!strcmp(old.system, "gba")) {
		assert(!strcmp(items[0].label, "Earlier save"));
		return 0;
	}
	assert(!strcmp(items[0].label, "level.sav"));
	return 0;
}

static int import_pick_row(const char *title, const char *msg, const char *const *rows, int n, int lit)
{
	assert(title && msg && rows && n && lit >= 0 && lit < n);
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
	char want[32];
	snprintf(want, sizeof want, "Import into Slot %d?", import_number);
	if (!strncmp(title, "Import into Slot ", 17)) {
		assert(n == 3 && !strcmp(rows[2], "Back"));
		return !strcmp(title, want) ? 0 : 1;
	}
	return 0;
}

static void import_unexpected(const char *title, const char *text, bool game)
{
	(void)game;
	if (!strcmp(title, "Save imported")) {
		imported_alerts++;
		return;
	}
	fprintf(stderr, "%s: %s\n", title, text);
	assert(false);
}
static const bb_slot_picker import_picker = {CART_NAME, TITLE, import_pick_row, import_unexpected, import_choose_row};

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
