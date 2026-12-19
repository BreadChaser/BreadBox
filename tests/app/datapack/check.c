/* Exercise the real install and recovery with canned responses and a private card. */
#include "app_config.h"
#include "bb_cheatdb.h"
#include "datapack_internal.h"
#include "bb_paths.h"
#include "bb_registry.h"
#include "presets.h"
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* The fixture card starts without any system-specific cache files. */
const bb_system_t *const bb_systems[] = {NULL};
const unsigned bb_system_count = 0;
bool bb_system_extension(const bb_system_t *system, const char *path)
{
	(void)system;
	(void)path;
	return false;
}

bool g_new3ds;
psx3d_config g_cfg;
char sw_opt[8][48];
bool config_in_game(void) { return false; }
void cheats_disc_changed(void) {}
void options_mark_updated(void) {}
bool config_rewind_on(void) { return false; }
unsigned bb_app_data_version(void) { return 25807; }
void log_printf(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vprintf(fmt, ap);
	va_end(ap);
}

#define CURRENT BBP_DATA_CURRENT_DIR "/manifest.json"
#define PRIOR BBP_DATA_PREVIOUS_DIR "/manifest.json"
#define NEW BBP_DATA_NEW_DIR
#define STATE BBP_DATA_STATE_FILE
#define DAY 86400
#define PLAYER BBP_CHEATS_DIR "/player.cht"
static const char player_data[] = "cheats = 1\ncheat0_code = 00000000 0001\n";
static unsigned builtin_reads, startup_reads, staged_settings_reads;

FILE *__real_fopen(const char *path, const char *mode);
FILE *__wrap_fopen(const char *path, const char *mode)
{
	if (!strncmp(path, "romfs:/presets/", sizeof("romfs:/presets/") - 1)) builtin_reads++;
	if (!strncmp(path, NEW "/settings/", sizeof(NEW "/settings/") - 1) && mode[0] == 'r') staged_settings_reads++;
	return __real_fopen(path, mode);
}

static void write_bytes(const char *path, const char *bytes, size_t size)
{
	FILE *f = fopen(path, "wb");
	assert(f && fwrite(bytes, 1, size, f) == size && !fclose(f));
}

static void check_bytes(const char *path, const char *bytes, size_t size)
{
	FILE *f = fopen(path, "rb");
	assert(f);
	for (size_t i = 0; i < size; i++) assert(fgetc(f) == (unsigned char)bytes[i]);
	assert(fgetc(f) == EOF && !ferror(f) && !fclose(f));
}

static void check_player(void) { check_bytes(PLAYER, player_data, sizeof(player_data) - 1); }

static unsigned server_pack, requests, assets;
static enum { NORMAL, OFFLINE, ABORT_MANIFEST, ABORT_ASSET, MISSING_MANIFEST, MISSING_ASSET, WRITE_FAIL } transport;
static bool stop_at_hash;

static int fetch(const char *url, const char *path, size_t limit, long *http)
{
	requests++;
	assert(!strncmp(url, APP_DATA_URL, sizeof(APP_DATA_URL) - 1));
	const char *file = url + sizeof(APP_DATA_URL) - 1;
	bool section = strcmp(file, "manifest.json") != 0;
	if (section) {
		assets++;
		assert(strtoul(file, NULL, 10) == server_pack);
	}
	if (transport == OFFLINE) return DP_FETCH_NET;
	if (transport == ABORT_MANIFEST || (transport == ABORT_ASSET && section)) return DP_FETCH_ABORT;
	if (transport == MISSING_MANIFEST || (transport == MISSING_ASSET && section)) {
		*http = 404;
		return DP_FETCH_OK;
	}
	if (transport == WRITE_FAIL && section) return DP_FETCH_FAIL;
	char input[200];
	if (section) snprintf(input, sizeof(input), "server/%s", file);
	else snprintf(input, sizeof(input), "server/%u/%s", server_pack, file);
	FILE *in = fopen(input, "rb"), *out = fopen(path, "wb");
	assert(in && out);
	*http = 200;
	int result = DP_FETCH_OK;
	char buf[256];
	for (size_t n; (n = fread(buf, 1, sizeof(buf), in));) {
		if (n > limit) { result = DP_FETCH_LIMIT; break; }
		assert(fwrite(buf, 1, n, out) == n);
		limit -= n;
	}
	assert(!ferror(in) && !fclose(in) && !fclose(out));
	stop_at_hash = section;
	return result;
}

static bool stop(void) { return stop_at_hash; }

static bool exists(const char *path)
{
	struct stat st;
	return !stat(path, &st);
}

static unsigned installed(const char *path)
{
	dp_manifest m;
	return dp_read(path, &m) ? m.pack : 0;
}

static unsigned refused(void)
{
	FILE *f = fopen(STATE, "rb");
	assert(f);
	unsigned bad;
	long long stamp;
	assert(fscanf(f, "last=%lld\nrefused=%u", &stamp, &bad) == 2);
	fclose(f);
	return bad;
}

static void work(unsigned n)
{
	server_pack = n;
	requests = assets = 0;
	datapack_work(fetch, NULL);
}

static void day(void)
{
	dp_test_now += DAY;
	assert(datapack_due());
}

static void poll_and_account(void)
{
	unsigned before = requests;
	datapack_poll();
	if (datapack_due()) datapack_work(fetch, NULL);
	assert(requests == before);
}

static void next(unsigned n)
{
	day();
	work(n);
	if (exists(NEW "/manifest.json")) poll_and_account();
}

static void vectors(const char *path)
{
	FILE *f = fopen(path, "rb");
	assert(f);
	char *line = NULL;
	size_t room = 0;
	unsigned lineno = 0;
	for (long n; (n = getline(&line, &room, f)) >= 0;) {
		lineno++;
		if (line[0] == '#' || line[0] == '\n') continue;
		bool ok = !strncmp(line, "ok ", 3) || !strncmp(line, "strict-bad ", 11);
		char *p = strchr(line, ' ');
		if (!p) p = line + n;
		else p++;
		dp_manifest m;
		if (dp_parse(p, line + n - p, &m) != ok) {
			fprintf(stderr, "manifest vector line %u: %s", lineno, line);
			exit(1);
		}
	}
	assert(!ferror(f));
	fclose(f);
	free(line);
}

static void cheat_source(unsigned want)
{
	bb_cheatdb db;
	assert(bb_cheatdb_open_list(&db, "romfs:/cheats/gba.bbc"));
	assert(db.source == want);
	uint32_t record;
	assert(bb_cheatdb_find(&db, (const uint8_t *)"ABCD", &record));
	bb_cheatdb_close(&db);
}

static bool yield_now(void) { return true; }

static void sliced_cheat_check(void)
{
	bb_cheatdb_cursor cursor = {0};
	assert(bb_cheatdb_verify("sliced.bbc", "c", 4, &cursor, yield_now) == BB_CHEATDB_MORE);
	assert(cursor.record == 1 && cursor.db.file);
	bb_cheatdb_close(&cursor.db);
	assert(bb_cheatdb_verify("sliced.bbc", "c", 4, &cursor, yield_now) == BB_CHEATDB_VALID);
	assert(cursor.record == 2 && !cursor.db.file);
	cursor = (bb_cheatdb_cursor){0};
	assert(bb_cheatdb_verify("sliced.bbc", "c", 4, &cursor, yield_now) == BB_CHEATDB_MORE);
	assert(!rename("sliced.bbc", "unlinked-name.bbc"));
	assert(bb_cheatdb_verify("sliced.bbc", "c", 4, &cursor, yield_now) == BB_CHEATDB_VALID);
	assert(cursor.record == 2 && !cursor.db.file);
}

static void legacy_settings(int baseline)
{
	static const char ini[] = "title = Legacy\nversion = 1\nserials = TEST99999\n";
	char version[16];
	int len = snprintf(version, sizeof(version), "%d\n", baseline + 1);
	assert(!mkdir(BBP_PRESETS_DIR, 0700));
	write_bytes(BBP_PRESETS_DIR "/VERSION", version, len);
	write_bytes(BBP_PRESETS_DIR "/legacy.ini", ini, sizeof(ini) - 1);
	datapack_init();
	assert(game_presets_pack() == baseline + 1);
	game_presets_disc_log("CD-ROM ID: TEST99999");
	assert(!strcmp(game_preset_source(), "sd"));
	check_bytes(BBP_PRESETS_DIR "/VERSION", version, len);
	check_bytes(BBP_PRESETS_DIR "/legacy.ini", ini, sizeof(ini) - 1);
	assert(!rename(BBP_PRESETS_DIR, BBP_PRESETS_PREVIOUS_DIR));
	datapack_init();
	assert(game_presets_pack() == baseline + 1 && !exists(BBP_PRESETS_DIR));
	game_presets_disc_log("CD-ROM ID: TEST99999");
	assert(!strcmp(game_preset_source(), "sd"));
	check_bytes(BBP_PRESETS_PREVIOUS_DIR "/VERSION", version, len);
	check_bytes(BBP_PRESETS_PREVIOUS_DIR "/legacy.ini", ini, sizeof(ini) - 1);
	assert(!unlink(BBP_PRESETS_PREVIOUS_DIR "/VERSION"));
	assert(!unlink(BBP_PRESETS_PREVIOUS_DIR "/legacy.ini"));
	assert(!rmdir(BBP_PRESETS_PREVIOUS_DIR));
	datapack_init();
	assert(game_presets_pack() == baseline);
}

static void low_space(void)
{
	unsigned current = installed(CURRENT), prior = installed(PRIOR);
	assert(current && prior);
	day();
	dp_test_free_bytes = 0;
	work(19);
	assert(!requests && !exists(NEW) && installed(CURRENT) == current && refused() == 0);
	check_player();
	day();
	dp_test_free_bytes = (4u << 20) + (128u << 10);
	work(19);
	assert(requests == 1 && !assets && !exists(NEW) && installed(CURRENT) == current && refused() == 0);
	assert(installed(PRIOR) == prior);
	check_player();
	dp_test_free_bytes = ~0ULL;
}

static void first_install(int baseline)
{
	assert(datapack_due());
	cheat_source(BB_CHEATDB_BUILTIN);
	work(1);
	assert(!datapack_due() && !installed(CURRENT) && installed(NEW "/manifest.json") == 1);
	assert(game_presets_pack() == baseline && assets == 2);
	/* Exiting before the idle validator runs leaves the daily check due. */
	datapack_pause_validation();
	assert(datapack_due());
	work(1);
	assert(!datapack_due() && installed(NEW "/manifest.json") == 1);
	datapack_init();
	assert(datapack_due() && !exists(NEW));
	unsigned boot_reads = builtin_reads, before = staged_settings_reads;
	work(1);
	assert(staged_settings_reads > before && builtin_reads == boot_reads);
	before = staged_settings_reads;
	poll_and_account();
	assert(installed(CURRENT) == 1 && !exists(NEW) && game_presets_pack() == baseline + 1);
	assert(staged_settings_reads == before && builtin_reads == boot_reads);
	check_player();
	cheat_source(BB_CHEATDB_PACK);
	assert(!datapack_due());
	work(2);
	assert(!requests);
	next(2);
	assert(requests == 1 && !assets && installed(CURRENT) == 2 && installed(PRIOR) == 1);
	next(1);
	assert(requests == 1 && !assets && installed(CURRENT) == 2 && installed(PRIOR) == 1 && refused() == 0);
	next(3);
	assert(!assets && installed(CURRENT) == 2 && refused() == 0);
}

static void damage(void)
{
	for (unsigned n = 4; n <= 16; n++) {
		next(n);
		assert(assets == 1 && installed(CURRENT) == 2 && installed(PRIOR) == 1);
		assert(refused() == n);
		check_player();
		datapack_init();
		next(n);
		assert(requests == 1 && !assets && refused() == n && installed(CURRENT) == 2);
	}
	cheat_source(BB_CHEATDB_PACK);
}

static void fallback(int baseline)
{
	next(17);
	assert(!assets && installed(CURRENT) == 17 && game_presets_pack() == baseline);
	cheat_source(BB_CHEATDB_BUILTIN);
	next(18);
	assert(!assets && installed(CURRENT) == 18 && game_presets_pack() == baseline);
	check_player();
	datapack_init();
	assert(!datapack_due() && game_presets_pack() == baseline);
	cheat_source(BB_CHEATDB_BUILTIN);
	next(19);
	assert(assets == 2 && installed(CURRENT) == 19 && game_presets_pack() == baseline + 3);
	next(20);
	assert(assets == 2 && installed(CURRENT) == 20 && installed(PRIOR) == 19);
	unsigned boot_reads = builtin_reads;
	datapack_init();
	assert(builtin_reads - boot_reads == startup_reads && game_presets_pack() == baseline + 4);
	FILE *f = fopen(BBP_DATA_CURRENT_DIR "/cheats-gba.bbc", "wb");
	assert(f && !fclose(f));
	cheat_source(BB_CHEATDB_PREVIOUS);
	assert(!unlink(BBP_DATA_CURRENT_DIR "/settings/COUNT"));
	boot_reads = builtin_reads;
	datapack_init();
	assert(game_presets_pack() == baseline + 3 && builtin_reads - boot_reads == startup_reads);
	next(21);
	assert(assets == 1 && installed(CURRENT) == 21 && game_presets_pack() == baseline);
	cheat_source(BB_CHEATDB_PACK);
}

static void network(void)
{
	const int modes[] = {MISSING_MANIFEST, MISSING_ASSET, WRITE_FAIL};
	for (size_t i = 0; i < sizeof(modes) / sizeof(*modes); i++) {
		transport = modes[i];
		next(22);
		assert(requests && !datapack_due() && refused() == 16 && installed(CURRENT) == 21);
	}
	transport = ABORT_MANIFEST;
	next(22);
	assert(datapack_due() && requests == 1 && !exists(NEW));
	transport = ABORT_ASSET;
	work(22);
	assert(datapack_due() && assets == 1 && !exists(NEW) && installed(CURRENT) == 21);
	transport = OFFLINE;
	work(23);
	assert(!datapack_due() && requests == 1);
	dp_test_ms += 30 * 60 * 1000 - 1;
	assert(!datapack_due());
	dp_test_ms++;
	assert(datapack_due());
	transport = NORMAL;
	stop_at_hash = false;
	server_pack = 23;
	datapack_work(fetch, stop);
	assert(datapack_due() && exists(NEW) && !installed(NEW "/manifest.json"));
	assert(installed(CURRENT) == 21 && refused() == 16);
}

static void power_cut(void)
{
	/* Previous valid manifest stays available when either rename is interrupted. */
	unsigned base = installed(CURRENT), prior = installed(PRIOR);
	assert(base && prior);
	for (int cut = 0; cut <= 1; cut++) {
		work(23);
		assert(installed(NEW "/manifest.json") == 23);
		dp_test_crash_after = cut;
		datapack_poll();
		dp_test_crash_after = -1;
		assert(installed(CURRENT) == (cut ? 0 : base));
		datapack_init();
		assert(installed(CURRENT) == base && installed(PRIOR) == prior && !exists(NEW));
		assert(!exists(BBP_DATA_RETIRED_DIR));
		day();
	}
	work(23);
	datapack_poll();
	assert(installed(CURRENT) == 23 && installed(PRIOR) == base);
	assert(installed(BBP_DATA_RETIRED_DIR "/manifest.json") == prior);
	datapack_init();
	assert(!exists(BBP_DATA_RETIRED_DIR) && installed(PRIOR) == base);
	work(23);
	assert(requests == 1 && !assets && !datapack_due());
	dp_test_now -= 5;
	assert(datapack_due());   /* clock corrected backwards */
}

static void nes_pack(void)
{
 work(24);
 poll_and_account();
 assert(installed(CURRENT)==24);
 const uint8_t key[16]={0x12,0x34,0x56,0x78,0,0,0x40};
 uint32_t record;
 bb_cheatdb db;
 assert(bb_cheatdb_open_list(&db,"romfs:/cheats/nes.bbc"));
 assert(db.source==BB_CHEATDB_PACK && bb_cheatdb_find_extended(&db,key,&record)==1);
 bb_cheatlist *list=bb_cheatlist_open(&db,&record,1,NULL,0,true);
 assert(list && bb_cheatlist_count(list)==1);
 char *code=bb_cheatlist_code(list,0,NULL);
 assert(code && !strcmp(code,"0003:0A"));
 free(code);
 bb_cheatlist_close(list);

 next(25);
 assert(installed(CURRENT)==24 && refused()==25);
 next(26);
 assert(installed(CURRENT)==24);
}

int main(int argc, char **argv)
{
	assert(argc == 2);
	vectors(argv[1]);
	sliced_cheat_check();
	dp_test_now = 2000000000;
	bbp_storage_prepare();
	assert(exists(BBP_CACHE_DIR));
	datapack_init();
	assert(exists(BBP_DATA_DIR));
	int baseline = game_presets_pack();
	startup_reads = builtin_reads;
	assert(baseline > 0 && startup_reads > 0);
	assert(!mkdir(BBP_CHEATS_DIR, 0700));
	write_bytes(PLAYER, player_data, sizeof(player_data) - 1);
	legacy_settings(baseline);
	first_install(baseline);
	low_space();
	damage();
	fallback(baseline);
	network();
	power_cut();
	nes_pack();
	puts("data pack runtime: manifest, validation, transport, fallback and cut-off swap PASS");
}
