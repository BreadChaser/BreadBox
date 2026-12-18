/* The shortcut resolver: what was verified is what starts. A snapshot published
 * while a row's identity is checked (the shared index of Game Boy, Game Boy Color
 * and NES) must lead to a search again, never to the neighbour now in that row. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "bb_forwarder_app.h"
#include "bb_forwarder_identity.h"
#include "forwarder_context.h"

const bb_forwarder_platform *bb_forwarder_io;
static const bb_system_t game_boy = {.id = "gb"};

/* Two snapshots: the second inserts a game before A, so A's old row holds B. */
static const char *const before[] = {"sdmc:/roms/A.gb", "sdmc:/roms/C.gb"};
static const char *const after[] = {"sdmc:/roms/B.gb", "sdmc:/roms/A.gb", "sdmc:/roms/C.gb"};
static const char *const *rows = before;
static int nrows = 2, publish_after_checks = -1, checks, polls, cancel_at = -1, cancel_in_check = -1;
static bool latched;
static unsigned generation = 1;
static bb_index_status_t phase = BB_INDEX_SCANNING;

static bool item(const bb_system_t *s, int row, bb_catalog_item *out)
{
	assert(s == &game_boy);
	if (row < 0 || row >= nrows)
		return false;
	memset(out, 0, sizeof(*out));
	snprintf(out->path, sizeof(out->path), "%s", rows[row]);
	return true;
}

static void publish(void)
{
	rows = after;
	nrows = 3;
	++generation;
}

/* The identity is the file's letter; the snapshot can change while it is read. */
bool bb_forwarder_identity(const bb_system_t *s, int row, const bb_catalog_item *it, uint8_t out[32],
			   bb_forwarder_system_identity ps1, const bb_forwarder_poll *poll)
{
	(void)s; (void)row; (void)ps1;
	assert(poll && poll->poll);   /* the search passes its poll into every content check */
	if (checks + 1 == cancel_in_check) {
		latched = true;          /* Cancel pressed while this game's content is read */
		assert(poll->poll(poll->ctx));
		return false;            /* the check stops */
	}
	memset(out, 0, 32);
	out[0] = (uint8_t)strrchr(it->path, '/')[1];
	if (++checks == publish_after_checks)
		publish();
	return true;
}
bool bb_forwarder_identity_ps1(int row, const char *path, uint8_t out[32], const bb_forwarder_poll *poll)
{ (void)row; (void)path; (void)out; (void)poll; return false; }

static int stat_path(const char *path, struct stat *st) { (void)path; memset(st, 0, sizeof(*st)); st->st_mode = S_IFREG; return 0; }
static bool cancel_search(void) { return ++polls == cancel_at || latched; }
static bool yield_search(bool settling) { (void)settling; return true; }
static void index_service(void) {}
static bool index_poll(bool on) { (void)on; return true; }
static bool library_final(const bb_system_t *s) { (void)s; return true; }
static bb_index_status_t index_status(void) { return phase; }
static const char *index_root(void) { return "sdmc:/roms"; }
static int count(const bb_system_t *s) { (void)s; return nrows; }
static unsigned snapshot(const bb_system_t *s) { (void)s; return generation; }
static char launched[512];
static bool launch_row(const bb_system_t *s, int row, const bb_catalog_item *it, char *path, size_t cap)
{
	(void)s; (void)row;
	snprintf(launched, sizeof(launched), "%s", it->path);
	return snprintf(path, cap, "%s", it->path) < (int)cap;
}

static const bb_forwarder_menu_io menu = {
	.item = item, .stat_path = stat_path, .cancel_search = cancel_search, .yield_search = yield_search,
	.index_service = index_service, .index_poll = index_poll, .library_final = library_final,
	.index_status = index_status, .index_root = index_root, .count = count, .generation = snapshot,
	.launch_row = launch_row,
};
static const bb_forwarder_platform platform = {.menu = &menu};

static bb_forwarder_resolution start(const char *hint, char letter)
{
	bb_forwarder_launch launch = {.system = &game_boy, .arg = "BBFW\1"};
	memcpy(launch.arg + BB_FORWARDER_SYSTEM_OFFSET, "gb", 3);
	launch.arg[BB_FORWARDER_ID_OFFSET] = (uint8_t)letter;
	snprintf((char *)launch.arg + BB_FORWARDER_PATH_OFFSET, BB_FORWARDER_PATH_SIZE, "%s", hint);
	launched[0] = 0;
	char path[512];
	return bb_forwarder_resolve(&launch, path, sizeof(path));
}

static void reset(int publish_at, bb_index_status_t state)
{
	rows = before;
	nrows = 2;
	generation = 1;
	checks = polls = 0;
	cancel_at = cancel_in_check = -1;
	latched = false;
	publish_after_checks = publish_at;
	phase = state;
}

static FILE *mode_file;
static FILE *open_mode(const char *path, const char *mode)
{
	assert(!strcmp(path, "romfs:/forwarder/old-mib") && !strcmp(mode, "rb"));
	return mode_file;
}

static void check_package_mode(void)
{
	const bb_forwarder_menu_io io = {.open = open_mode, .getc = fgetc, .error = ferror, .close = fclose};
	assert(!bb_forwarder_old_mib(&io));
	const unsigned cases[][3] = {{64, 1, 64}, {80, 1, 80}, {0, 0, 0}, {96, 1, 0}, {80, 2, 0}};
	for (unsigned i = 0; i < sizeof(cases) / sizeof(*cases); ++i) {
		mode_file = tmpfile();
		assert(mode_file);
		for (unsigned j = 0; j < cases[i][1]; ++j)
			assert(fputc(cases[i][0], mode_file) != EOF);
		rewind(mode_file);
		assert(bb_forwarder_old_mib(&io) == cases[i][2]);
	}
}

int main(void)
{
	check_package_mode();
	bb_forwarder_io = &platform;
	/* The hint's row is verified, then the snapshot is replaced and reordered before launch. */
	reset(1, BB_INDEX_SCANNING);
	assert(start("sdmc:/roms/A.gb", 'A') == BB_FW_RESOLVE_OK && !strcmp(launched, "sdmc:/roms/A.gb"));
	assert(checks >= 2);   /* searched again in the new snapshot */
	/* The same while the whole library is searched after the index ended. */
	reset(2, BB_INDEX_COMPLETE);
	assert(start("sdmc:/roms/old/C.gb", 'C') == BB_FW_RESOLVE_OK && !strcmp(launched, "sdmc:/roms/C.gb"));
	/* An index that ended with a read error still searches what it published. */
	reset(-1, BB_INDEX_ERROR);
	assert(start("sdmc:/roms/moved/C.gb", 'C') == BB_FW_RESOLVE_OK && !strcmp(launched, "sdmc:/roms/C.gb"));
	reset(-1, BB_INDEX_ERROR);
	assert(start("sdmc:/roms/Z.gb", 'Z') == BB_FW_RESOLVE_UNLISTED && !launched[0]);
	reset(-1, BB_INDEX_COMPLETE);
	assert(start("sdmc:/roms/Z.gb", 'Z') == BB_FW_RESOLVE_MISSING && !launched[0]);
	/* B in the last look before the game starts: nothing launches. */
	reset(-1, BB_INDEX_COMPLETE);
	cancel_at = 3;   /* loop, the hint row's check, then the look before launch */
	assert(start("sdmc:/roms/A.gb", 'A') == BB_FW_RESOLVE_CANCELED && !launched[0]);
	/* Cancel inside the last candidate's check: no "Game not found", Home. */
	reset(-1, BB_INDEX_COMPLETE);
	cancel_in_check = 2;   /* the full search's second and last row */
	assert(start("sdmc:/roms/Z.gb", 'Z') == BB_FW_RESOLVE_CANCELED && !launched[0]);
	puts("forwarder launch: ok");
	return 0;
}
