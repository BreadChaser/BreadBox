#include "../app/covers/sdk.h"
#include "bb_names.h"
#include "safefile.h"
#include "../app/covers/implementation.h"
#include "gb_boxart.h"

#define L0 (&covers_lanes[0])

bool breadbox_import_pause(void) { return true; }
void breadbox_import_resume(void) {}
bool bb_update_installing(void) { return false; }
bool bb_update_committed(void) { return false; }
bool bb_update_net_busy(void) { return false; }
bool bb_update_net_stop(void) { return false; }
void svcSleepThread(long long ns) { (void)ns; }

static const char *const gb_exts[] = { ".gb", ".gbc", NULL };
static const bb_spine_art gb_spine = { .raw_first = false };
static const bb_system_t gb_sys = {
	.id = "gb",
	.cover_db = "Nintendo - Game Boy|Nintendo - Game Boy Color",
	.extensions = gb_exts,
	.cover_candidates = gb_boxart_candidates,
	.spine_art = &gb_spine,
};
const bb_system_t *const bb_systems[] = { &gb_sys };
const unsigned bb_system_count = 1;
const bb_system_t *bb_system_by_id(const char *id) { return !strcmp(id, "gb") ? &gb_sys : NULL; }
bool bb_index_get(const bb_system_t *s, int i, char *p, size_t cap, bb_entry *e)
{
	(void)s; (void)i; (void)p; (void)cap; (void)e;
	return false;
}

static void reset_log(const char *log_path)
{
	FILE *f = fopen(log_path, "wb");
	assert(f && !fclose(f));
}

static void expect_log(const char *log_path, const char *want)
{
	char buf[4096] = {0};
	FILE *f = fopen(log_path, "rb");
	assert(f);
	size_t n = fread(buf, 1, sizeof(buf) - 1, f);
	fclose(f);
	buf[n] = 0;
	if (strcmp(buf, want)) {
		fprintf(stderr, "MISMATCH!\n--- got ---\n%s--- want ---\n%s", buf, want);
		abort();
	}
}

static void run_fetch(const char *key, const char *path, bool expect_ok)
{
	game_t g = {0};
	char keybuf[256], disc[PATH_LEN];
	snprintf(keybuf, sizeof(keybuf), "%s", key);
	snprintf(disc, sizeof(disc), "%s", path);
	g.cover_key = keybuf;
	g.ndiscs = 1;
	g.discs[0] = disc;
	bool retry = true;
	cover_t c = {0};
	bool ok = fetch_cover(L0, &g, &retry, &c);
	assert(ok == expect_ok);
	if (ok) covers_buf_free(c.data);
}

int main(void)
{
	const char *log_path = getenv("GB_REQ_LOG");
	assert(log_path && *log_path);
	covers_init();
	covers_paused = false;
	sw_nonet = false;
	covers_net_retry_at = 0;

	/* 1. All 6 Issue #28 plain filenames hit on the very first HTTP request! */
	reset_log(log_path);
	run_fetch("gb/1/Wario Land 3", "roms/Wario Land 3.gbc", true);
	expect_log(log_path, "Nintendo - Game Boy Color|Wario Land 3 (World) (En,Ja)\n");

	reset_log(log_path);
	run_fetch("gb/1/Wario Land 2", "roms/Wario Land 2.gbc", true);
	expect_log(log_path, "Nintendo - Game Boy Color|Wario Land 2 (USA, Europe) (SGB Enhanced) (GB Compatible)\n");

	reset_log(log_path);
	run_fetch("gb/0/Wario Land", "roms/Wario Land.gb", true);
	expect_log(log_path, "Nintendo - Game Boy|Wario Land - Super Mario Land 3 (World)\n");

	reset_log(log_path);
	run_fetch("gb/1/The Legend of Zelda Oracle of Seasons", "roms/The Legend of Zelda Oracle of Seasons.gbc", true);
	expect_log(log_path, "Nintendo - Game Boy Color|Legend of Zelda, The - Oracle of Seasons (USA, Australia)\n");

	reset_log(log_path);
	run_fetch("gb/1/The Legend of Zelda Oracle of Ages", "roms/The Legend of Zelda Oracle of Ages.gbc", true);
	expect_log(log_path, "Nintendo - Game Boy Color|Legend of Zelda, The - Oracle of Ages (USA, Australia)\n");

	reset_log(log_path);
	run_fetch("gb/1/The Legend of Zelda Link's Awakening DX", "roms/The Legend of Zelda Link's Awakening DX.gbc", true);
	expect_log(log_path, "Nintendo - Game Boy Color|Legend of Zelda, The - Link's Awakening DX (USA, Europe) (SGB Enhanced) (GB Compatible)\n");

	/* 2. Cross-DB match: GBC game with .gb extension fetches directly from GBC DB. */
	reset_log(log_path);
	run_fetch("gb/0/The Legend of Zelda Link's Awakening DX", "roms/The Legend of Zelda Link's Awakening DX.gb", true);
	expect_log(log_path, "Nintendo - Game Boy Color|Legend of Zelda, The - Link's Awakening DX (USA, Europe) (SGB Enhanced) (GB Compatible)\n");

	/* 3. Cross-DB match: GB game with .gbc extension fetches directly from GB DB. */
	reset_log(log_path);
	run_fetch("gb/1/Super Mario Land (World)", "roms/Super Mario Land (World).gbc", true);
	expect_log(log_path, "Nintendo - Game Boy|Super Mario Land (World)\n");

	/* 4. Unlisted title falls back across GB DB -> GBC DB. */
	reset_log(log_path);
	run_fetch("gb/0/Unlisted Color Title", "roms/Unlisted Color Title.gb", true);
	expect_log(log_path,
	           "Nintendo - Game Boy|Unlisted Color Title\n"
	           "Nintendo - Game Boy Color|Unlisted Color Title\n");

	covers_exit();
	puts("GB multidb fetch PASS: all 6 Issue #28 titles + cross-DB fallback");
	return 0;
}
