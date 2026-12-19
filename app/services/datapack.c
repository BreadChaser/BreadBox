/* The cover lane downloads and stages. The idle library validates and publishes. */
#include "datapack_internal.h"
#include "bb_paths.h"
#include "app_version.h"
#include "bb_cheatdb.h"
#include "cold_code.h"
#include "preset_pack.h"
#include "safefile.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
void log_printf(const char *fmt, ...);

#ifdef BB_USE_RESIDENT_MODULE
#include <3ds.h>
#include "datapack_module.h"
#include "resident_module.h"

BB_MENU_OBJECT_TEXT_CONST;

static int *datapack_errno(void) { return &errno; }
static long long datapack_millis(void) { return (long long)osGetTime(); }

static bool card_space(unsigned *cluster, unsigned long long *bytes)
{
	FS_ArchiveResource card;
	if (R_FAILED(FSUSER_GetSdmcArchiveResource(&card)) || !card.clusterSize) return false;
	*cluster = card.clusterSize;
	*bytes = (unsigned long long)*cluster * card.freeClusters;
	return true;
}

static const struct bb_datapack_io io = {
	.error = datapack_errno,
	.card_space = card_space,
	.now_ms = datapack_millis,
	.time = time,
	.malloc = malloc,
	.calloc = calloc,
	.free = free,
	.log_printf = log_printf,
	.fopen = fopen,
	.fread = fread,
	.ferror = ferror,
	.feof = feof,
	.fclose = fclose,
	.fprintf = fprintf,
	.sscanf = sscanf,
	.snprintf = snprintf,
	.stat = stat,
	.mkdir = mkdir,
	.rename = rename,
	.unlink = unlink,
	.bb_app_data_version = bb_app_data_version,
	.defaults_version = defaults_version,
	.safe_recover = safe_recover,
	.safe_begin = safe_begin,
	.safe_finish = safe_finish,
	.dp_clear = dp_clear,
	.dp_manifest_move = dp_manifest_move,
	.dp_read = dp_read,
	.dp_unpack = dp_unpack,
	.dp_verify = dp_verify,
	.bb_cheatdb_close = bb_cheatdb_close,
	.bb_cheatdb_set_packs = bb_cheatdb_set_packs,
	.bb_cheatdb_verify = bb_cheatdb_verify,
	.game_presets_builtin_pack = game_presets_builtin_pack,
	.game_presets_init = game_presets_init,
	.game_presets_discard = game_presets_discard,
	.game_presets_prepare = game_presets_prepare,
	.game_presets_publish = game_presets_publish,
};

static const bb_datapack_api *datapack_api(void)
{
	return bb_resident_exports_get()->datapack;
}

#ifdef BB_DATAPACK_FIXTURE
static bool fixture_enabled;
bool datapack_fixture_enabled(void) { return fixture_enabled; }
#endif

void datapack_init(void)
{
#ifdef BB_DATAPACK_FIXTURE
	struct stat st;
	fixture_enabled = !stat(BBP_DATA_FIXTURE_DIR "/manifest.json", &st) || errno != ENOENT;
	datapack_api()->init(&io, fixture_enabled);
#else
	datapack_api()->init(&io, false);
#endif
}

bool datapack_due(void) { return datapack_api()->due(); }
void datapack_work(dp_fetch_fn fetch, bool (*stop)(void)) { datapack_api()->work(fetch, stop); }
void datapack_poll(void) { datapack_api()->poll(); }
void datapack_pause_validation(void) { datapack_api()->pause_validation(); }
dp_check_state datapack_check_status(void) { return datapack_api()->check_status(); }

#else
#ifdef BB_RESIDENT_MODULE_BUILD
#include "datapack_module.h"

static const struct bb_datapack_io *dp_io;
static bool fixture_enabled;
#define datapack_due mod_datapack_due
bool mod_datapack_due(void);
#define datapack_work mod_datapack_work
#define datapack_poll mod_datapack_poll
#define datapack_pause_validation mod_datapack_pause_validation
#define datapack_check_status mod_datapack_check_status
extern enum dp_kind mod_dp_section_kind(const dp_section *s);
#define dp_section_kind mod_dp_section_kind
#undef errno
#define errno (*dp_io->error())
#undef time
#define time(...) dp_io->time(__VA_ARGS__)
#undef malloc
#define malloc(...) dp_io->malloc(__VA_ARGS__)
#undef calloc
#define calloc(...) dp_io->calloc(__VA_ARGS__)
#undef free
#define free(...) dp_io->free(__VA_ARGS__)
#undef log_printf
#define log_printf(...) dp_io->log_printf(__VA_ARGS__)
#undef fopen
#define fopen(...) dp_io->fopen(__VA_ARGS__)
#undef fread
#define fread(...) dp_io->fread(__VA_ARGS__)
#undef ferror
#define ferror(...) dp_io->ferror(__VA_ARGS__)
#undef feof
#define feof(...) dp_io->feof(__VA_ARGS__)
#undef fclose
#define fclose(...) dp_io->fclose(__VA_ARGS__)
#undef fprintf
#define fprintf(...) dp_io->fprintf(__VA_ARGS__)
#undef sscanf
#define sscanf(...) dp_io->sscanf(__VA_ARGS__)
#undef snprintf
#define snprintf(...) dp_io->snprintf(__VA_ARGS__)
#undef stat
#define stat(...) dp_io->stat(__VA_ARGS__)
#undef mkdir
#define mkdir(...) dp_io->mkdir(__VA_ARGS__)
#undef rename
#define rename(...) dp_io->rename(__VA_ARGS__)
#undef unlink
#define unlink(...) dp_io->unlink(__VA_ARGS__)
#undef bb_app_data_version
#define bb_app_data_version(...) dp_io->bb_app_data_version(__VA_ARGS__)
#undef defaults_version
#define defaults_version(...) dp_io->defaults_version(__VA_ARGS__)
#undef safe_recover
#define safe_recover(...) dp_io->safe_recover(__VA_ARGS__)
#undef safe_begin
#define safe_begin(...) dp_io->safe_begin(__VA_ARGS__)
#undef safe_finish
#define safe_finish(...) dp_io->safe_finish(__VA_ARGS__)
#undef dp_clear
#define dp_clear(...) dp_io->dp_clear(__VA_ARGS__)
#undef dp_manifest_move
#define dp_manifest_move(...) dp_io->dp_manifest_move(__VA_ARGS__)
#undef dp_read
#define dp_read(...) dp_io->dp_read(__VA_ARGS__)
#undef dp_unpack
#define dp_unpack(...) dp_io->dp_unpack(__VA_ARGS__)
#undef dp_verify
#define dp_verify(...) dp_io->dp_verify(__VA_ARGS__)
#undef bb_cheatdb_close
#define bb_cheatdb_close(...) dp_io->bb_cheatdb_close(__VA_ARGS__)
#undef bb_cheatdb_set_packs
#define bb_cheatdb_set_packs(...) dp_io->bb_cheatdb_set_packs(__VA_ARGS__)
#undef bb_cheatdb_verify
#define bb_cheatdb_verify(...) dp_io->bb_cheatdb_verify(__VA_ARGS__)
#undef game_presets_builtin_pack
#define game_presets_builtin_pack(...) dp_io->game_presets_builtin_pack(__VA_ARGS__)
#undef game_presets_init
#define game_presets_init(...) dp_io->game_presets_init(__VA_ARGS__)
#undef game_presets_discard
#define game_presets_discard(...) dp_io->game_presets_discard(__VA_ARGS__)
#undef game_presets_prepare
#define game_presets_prepare(...) dp_io->game_presets_prepare(__VA_ARGS__)
#undef game_presets_publish
#define game_presets_publish(...) dp_io->game_presets_publish(__VA_ARGS__)

#elif defined(__3DS__)
#include <3ds.h>
BB_MENU_OBJECT;
#ifdef BB_ALL_THREE_MENU_TAIL
BB_MENU_TEXT_STRINGS;
#endif
#endif

#define BUILTIN_SETTINGS "romfs:/presets"
#define CURRENT_SETTINGS BBP_DATA_CURRENT_DIR "/settings"
#define PREVIOUS_SETTINGS BBP_DATA_PREVIOUS_DIR "/settings"
#define NEW_DIR BBP_DATA_NEW_DIR
#define NEW_SETTINGS NEW_DIR "/settings"
#define RETIRED BBP_DATA_RETIRED_DIR
#define STATE BBP_DATA_STATE_FILE
#define TEMP BBP_DATA_DOWNLOAD_FILE
#define MANIFEST "manifest.json"
#define DAY (24 * 60 * 60)
#define OFFLINE_MS (30 * 60 * 1000LL)
#define VALIDATE_SLICE_MS 3
#define SAVE_ROOM (4u << 20)

typedef struct {
	dp_manifest next;
	unsigned section, prior_cheats;
	bb_cheatdb_cursor cursor;
	game_preset_pack *settings;
} candidate;

static candidate *pending;   /* published with release/acquire; one producer, one consumer */
enum { CHECK_INSTALLED = 1, CHECK_FAILED, CHECK_REFUSED };
/* Finished candidates hand the state-file write back to the cover worker. */
static unsigned completed;
static dp_check_state check_status;
dp_check_state datapack_check_status(void)
{
 return __atomic_load_n(&check_status,__ATOMIC_ACQUIRE);
}
static unsigned app_version, refused;
static long long last_check, retry_at;
static bool enabled;
static long long validate_until;

#ifdef DATAPACK_TEST
long long dp_test_now, dp_test_ms;
unsigned long long dp_test_free_bytes = ~0ULL;
int dp_test_crash_after = -1;
#define now_s() dp_test_now
#define now_ms() dp_test_ms
#elif defined(BB_RESIDENT_MODULE_BUILD)
#define now_s() ((long long)time(NULL))
#define now_ms() dp_io->now_ms()
#else
#define now_s() ((long long)time(NULL))
#define now_ms() ((long long)osGetTime())
#endif

static const char *file_for(enum dp_kind kind)
{
	static const char *const files[] = {"cheats-ps1.bbc", "cheats-gba.bbc", "cheats-gb.bbc",
#ifdef BB_CHEAT_EXTENDED_KEY
 "cheats-nes.bbc",
#endif
 "game-settings.pack"};
	return files[kind];
}

static bool absent(const char *path)
{
	struct stat st;
	return stat(path, &st) && errno == ENOENT;
}

static const dp_section *find(const dp_manifest *m, enum dp_kind kind)
{
	for (unsigned i = 0; i < m->count; i++)
		if (dp_section_kind(&m->sections[i]) == kind) return &m->sections[i];
	return NULL;
}

static bool supported(const dp_section *s, enum dp_kind kind)
{
	if (kind == DP_SETTINGS)
		return s->format == 1 && s->schema == PRESET_SCHEMA_VERSION && s->defaults == (unsigned)defaults_version() &&
		       s->version >= (unsigned)game_presets_builtin_pack();
	return kind < DP_SETTINGS && s->format == 3;
}

static unsigned cheat_mask(const dp_manifest *m)
{
	if (m->builtin || m->app_min > app_version) return 0;
	unsigned mask = 0;
	for (unsigned i = 0; i < m->count; i++) {
		const dp_section *s = &m->sections[i];
		enum dp_kind kind = dp_section_kind(s);
		if (kind < DP_SETTINGS && supported(s, kind)) mask |= 1u << kind;
	}
	return mask;
}

static void select_cheats(const dp_manifest *m)
{
	unsigned current = cheat_mask(m), previous = 0;
	if (current) {
		dp_manifest *old = malloc(sizeof(*old));
		if (old && dp_read(BBP_DATA_PREVIOUS_DIR "/" MANIFEST, old)) previous = cheat_mask(old);
		free(old);
	}
	bb_cheatdb_set_packs(current, previous);
}

static void read_state(void)
{
	safe_recover(STATE);
	FILE *f = fopen(STATE, "r");
	if (!f) return;
	char text[64], tail;
	size_t n = fread(text, 1, sizeof(text) - 1, f);
	text[n] = 0;
	long long checked;
	unsigned bad;
	if (!ferror(f) && feof(f) &&
	    sscanf(text, "last=%18lld\nrefused=%6u%c", &checked, &bad, &tail) == 3 &&
	    tail == '\n' && checked >= 0 && bad <= DP_PACK_MAX) {
		last_check = checked;
		refused = bad;
	}
	fclose(f);
}

static void finish(const char *message, unsigned bad, dp_check_state state)
{
	log_printf("data pack: %s\n", message);
	refused = bad > refused ? bad : refused;
	long long checked = now_s();
	FILE *f = safe_begin(STATE);
	if (f) {
		bool ok = fprintf(f, "last=%lld\nrefused=%u\n", checked, refused) > 0;
		safe_finish(f, STATE, ok);
	}
	__atomic_store_n(&last_check, checked, __ATOMIC_RELEASE);
	__atomic_store_n(&check_status,state,__ATOMIC_RELEASE);
}

static bool read_count(const char *dir, unsigned *count)
{
	char path[DP_PATH_MAX];
	snprintf(path, sizeof(path), "%s/COUNT", dir);
	FILE *f = fopen(path, "r");
	if (!f) return false;
	char text[8], tail;
	size_t n = fread(text, 1, sizeof(text) - 1, f);
	text[n] = 0;
	bool ok = !ferror(f) && feof(f) && sscanf(text, "%3u%c", count, &tail) == 2 &&
	          tail == '\n' && *count && *count < 256;
	fclose(f);
	return ok;
}

static game_preset_pack *prepare_settings(const dp_section *s, const char *dir, bool (*stop)(void))
{
	unsigned count;
	return read_count(dir, &count) ? game_presets_prepare(dir, s->version, count, stop) : NULL;
}

static bool load_settings_from(const dp_manifest *m, const char *dir)
{
	const dp_section *s = find(m, DP_SETTINGS);
	if (m->builtin || m->app_min > app_version || !s || !supported(s, DP_SETTINGS)) return false;
	game_preset_pack *settings = prepare_settings(s, dir, NULL);
	if (!settings) return false;
	game_presets_publish(settings, dir);
	return true;
}

static void load_settings(void)
{
	dp_manifest *m = malloc(sizeof(*m));
	bb_cheatdb_set_packs(0, 0);
	if (!m) { game_presets_init(BUILTIN_SETTINGS, NULL); return; }
	if (!dp_read(BBP_DATA_CURRENT_DIR "/" MANIFEST, m)) {
		/* Keep settings installed by older BreadBox versions, including their cut-off swap. */
		game_presets_init(BUILTIN_SETTINGS, absent(BBP_PRESETS_DIR) ? BBP_PRESETS_PREVIOUS_DIR : BBP_PRESETS_DIR);
	} else {
		select_cheats(m);
		game_presets_init(BUILTIN_SETTINGS, NULL);
		if (!m->builtin && m->app_min <= app_version && find(m, DP_SETTINGS) &&
		    !load_settings_from(m, CURRENT_SETTINGS) &&
		    dp_read(BBP_DATA_PREVIOUS_DIR "/" MANIFEST, m))
			load_settings_from(m, PREVIOUS_SETTINGS);
	}
	free(m);
}

#ifdef BB_DATAPACK_FIXTURE
static bool fixture_enabled;
bool datapack_fixture_enabled(void) { return fixture_enabled; }
#endif

#ifdef BB_RESIDENT_MODULE_BUILD
static void mod_datapack_init(const struct bb_datapack_io *io, bool fixture)
{
	dp_io = io;
	fixture_enabled = fixture;
#else
void datapack_init(void)
{
#endif
#if defined(DATAPACK_TEST)
	if (pending) {
		bb_cheatdb_close(&pending->cursor.db);
		game_presets_discard(pending->settings);
		free(pending);
		pending = NULL;
	}
	completed = 0;
#endif
	last_check = retry_at = 0;
	check_status = DP_CHECK_WAITING;
	refused = 0;
	app_version = bb_app_data_version();
#ifdef BB_DATAPACK_FIXTURE
	fixture_enabled = !absent(BBP_DATA_FIXTURE_DIR "/manifest.json");
#endif
	enabled = !mkdir(BBP_DATA_DIR, 0777) || errno == EEXIST;
	if (enabled) {
		if (absent(BBP_DATA_CURRENT_DIR) && !absent(BBP_DATA_PREVIOUS_DIR)) {
			if (!rename(BBP_DATA_PREVIOUS_DIR, BBP_DATA_CURRENT_DIR)) log_printf("data pack: restored previous pack\n");
			else enabled = false;   /* keep its only copy available for recovery */
		}
		if (enabled && absent(BBP_DATA_PREVIOUS_DIR) && !absent(RETIRED))
			enabled = rename(RETIRED, BBP_DATA_PREVIOUS_DIR) == 0;
		if (enabled) {
			dp_clear(NEW_DIR, NULL);
			dp_clear(RETIRED, NULL);
			unlink(TEMP);
			read_state();
		}
	}
	load_settings();
	if(!enabled)check_status=DP_CHECK_FAILED;
 else if(!datapack_due())check_status=DP_CHECK_DONE;
}

bool datapack_due(void)
{
	if (!enabled || __atomic_load_n(&pending, __ATOMIC_ACQUIRE)) return false;
	if (__atomic_load_n(&completed, __ATOMIC_ACQUIRE)) return true;
	if (now_ms() < retry_at) return false;
	long long now = now_s(), last = __atomic_load_n(&last_check, __ATOMIC_ACQUIRE);
	return !last || now < last || now - last >= DAY;
}

static enum dp_result fetch_file(dp_fetch_fn fetch, unsigned pack, const char *file, const char *path, size_t size)
{
	char url[192];
	long http = 0;
	if (pack) snprintf(url, sizeof(url), APP_DATA_URL "%u/%s", pack, file);
	else snprintf(url, sizeof(url), APP_DATA_URL "%s", file);
	int result = fetch(url, path, size, &http);
	if (result == DP_FETCH_ABORT) return DP_STOP;
	if (result == DP_FETCH_NET) {
		retry_at = now_ms() + OFFLINE_MS;
		__atomic_store_n(&check_status,DP_CHECK_OFFLINE,__ATOMIC_RELEASE);
		return DP_STOP;
	}
	if (http == 200 && result == DP_FETCH_LIMIT) return DP_DAMAGE;
	return result == DP_FETCH_OK && http == 200 ? DP_OK : DP_IO;
}

static enum dp_result stage_section(dp_fetch_fn fetch, unsigned pack, const dp_section *s, const dp_manifest *current, bool (*stop)(void))
{
	enum dp_kind kind = dp_section_kind(s);
	if (!supported(s, kind)) return DP_OK;
	if (stop && stop()) return DP_STOP;
	char path[DP_PATH_MAX], old[DP_PATH_MAX];
	snprintf(path, sizeof(path), NEW_DIR "/%s", file_for(kind));

	/* Re-read and hash unchanged local files while copying them. A damaged copy can be fetched again. */
	const dp_section *same = current ? find(current, kind) : NULL;
	enum dp_result r = DP_IO;
	if (same && same->size == s->size && !strcmp(same->sha, s->sha)) {
		snprintf(old, sizeof(old), BBP_DATA_CURRENT_DIR "/%s", file_for(kind));
		r = dp_verify(old, path, s, stop);
	}
	if (r != DP_OK && r != DP_STOP) {
		r = fetch_file(fetch, pack, s->file, path, s->size);
		if (r == DP_OK) r = dp_verify(path, NULL, s, stop);
	}
	if (r == DP_OK && kind == DP_SETTINGS) r = dp_unpack(path, NEW_SETTINGS, s->version, stop);
	return r;
}

static bool staging_fits(const dp_manifest *manifest)
{
#ifdef DATAPACK_TEST
	unsigned cluster = 32768;
	unsigned long long free = dp_test_free_bytes;
#elif defined(BB_RESIDENT_MODULE_BUILD)
	unsigned cluster;
	unsigned long long free;
	if (!dp_io->card_space(&cluster, &free)) return false;
#else
	FS_ArchiveResource card;
	if (R_FAILED(FSUSER_GetSdmcArchiveResource(&card)) || !card.clusterSize) return false;
	unsigned cluster = card.clusterSize;
	unsigned long long free = (unsigned long long)cluster * card.freeClusters;
#endif
	/* Free clusters already exclude both installed copies. The swap moves their
	 * directory entries. Budget the bounded manifest and a new directory first. */
	unsigned long long need = SAVE_ROOM + DP_MANIFEST_MAX + 2ULL * cluster;
	for (unsigned i = 0; manifest && i < manifest->count; i++) {
		const dp_section *s = &manifest->sections[i];
		enum dp_kind kind = dp_section_kind(s);
		if (!supported(s, kind)) continue;
		need += s->size + (unsigned long long)cluster;  /* stored section, rounded up */
		if (kind == DP_SETTINGS) {
			/* Unpacked bytes cannot exceed the archive. Each INI, VERSION,
			 * COUNT and folder may need its own cluster of overhead. */
			need += s->size + 258ULL * cluster + (64u << 10); /* FAT name entries */
		}
	}
	return free >= need;
}

static enum dp_result stage(candidate *c, dp_fetch_fn fetch, bool (*stop)(void), bool *ready)
{
	if (!staging_fits(NULL)) return DP_IO;
	enum dp_result result = fetch_file(fetch, 0, MANIFEST, TEMP, DP_MANIFEST_MAX);
	if (result != DP_OK) return result;
	if (!dp_read(TEMP, &c->next)) { c->next.pack = 0; return DP_DAMAGE; }
	dp_manifest *current = malloc(sizeof(*current));
	if (!current) return DP_IO;
	if (!dp_read(BBP_DATA_CURRENT_DIR "/" MANIFEST, current)) *current = (dp_manifest){0};
	bool newer = c->next.pack > current->pack && c->next.pack > refused;
	if (!newer || c->next.app_min > app_version) {
		free(current);
		return DP_OK;   /* nothing staged */
	}
	if (!staging_fits(&c->next) || !dp_clear(RETIRED, stop) || !dp_clear(NEW_DIR, stop) || mkdir(NEW_DIR, 0777)) {
		free(current);
		return stop && stop() ? DP_STOP : DP_IO;
	}
	c->prior_cheats = cheat_mask(current);
	for (unsigned i = 0; i < c->next.count && result == DP_OK; i++)
		result = stage_section(fetch, c->next.pack, &c->next.sections[i], current, stop);
	free(current);
	const dp_section *settings = find(&c->next, DP_SETTINGS);
	if (result == DP_OK && settings && supported(settings, DP_SETTINGS)) {
		c->settings = prepare_settings(settings, NEW_SETTINGS, stop);
		if (!c->settings) result = stop && stop() ? DP_STOP : DP_DAMAGE;
	}
	if (result == DP_OK && !dp_manifest_move(TEMP, NEW_DIR)) result = DP_IO;
	if (result == DP_OK && stop && stop()) result = DP_STOP;
	*ready = result == DP_OK;
	return result;
}

void datapack_work(dp_fetch_fn fetch, bool (*stop)(void))
{
	if (!datapack_due()) return;
	__atomic_store_n(&check_status,DP_CHECK_ACTIVE,__ATOMIC_RELEASE);
	unsigned done = __atomic_exchange_n(&completed, 0, __ATOMIC_ACQ_REL);
	if (done) {
		finish(done == CHECK_INSTALLED ? "download checked" :
		       done == CHECK_FAILED ? "could not install data" : "refused damaged data",
		       done >= CHECK_REFUSED ? done - CHECK_REFUSED : 0,
		       done == CHECK_INSTALLED ? DP_CHECK_DONE : DP_CHECK_FAILED);
		dp_clear(done == CHECK_INSTALLED ? RETIRED : NEW_DIR, stop);
		return;
	}
	candidate *c = calloc(1, sizeof(*c));
	if (!c) { finish("could not allocate staging state", 0, DP_CHECK_FAILED); return; }
	bool ready = false;
	enum dp_result r = stage(c, fetch, stop, &ready);
	if (ready) {
		__atomic_store_n(&pending, c, __ATOMIC_RELEASE);
		return;   /* the main thread owns everything in new/, including c */
	}
	game_presets_discard(c->settings);
	/* A paused worker leaves disposable staging files for the next check or startup. */
	if (!stop || !stop()) {
		unlink(TEMP);
		dp_clear(NEW_DIR, stop);
		if (!stop || !stop()) {
			if (r == DP_OK) finish("already checked, current or too new", 0, DP_CHECK_DONE);
			else if (r == DP_DAMAGE) finish("refused damaged data", c->next.pack, DP_CHECK_FAILED);
			else if (r == DP_IO) finish("could not stage data", 0, DP_CHECK_FAILED);
		}
	}
	free(c);
	if(!ready && __atomic_load_n(&check_status,__ATOMIC_ACQUIRE)==DP_CHECK_ACTIVE)
		__atomic_store_n(&check_status,DP_CHECK_WAITING,__ATOMIC_RELEASE);
}

static bool install(void)
{
	bool have_current = !absent(BBP_DATA_CURRENT_DIR);
	bool parked = false;
	if (have_current && !absent(BBP_DATA_PREVIOUS_DIR)) {
		/* Park the older copy using one rename. The worker prunes it before a later
		 * install, so the main thread does not unlink an entire settings folder. */
		if (rename(BBP_DATA_PREVIOUS_DIR, RETIRED)) return false;
		parked = true;
	}
#ifdef DATAPACK_TEST
	if (dp_test_crash_after == 0) return false;
#endif
	if (have_current && rename(BBP_DATA_CURRENT_DIR, BBP_DATA_PREVIOUS_DIR)) {
		if (parked) rename(RETIRED, BBP_DATA_PREVIOUS_DIR);
		return false;
	}
#ifdef DATAPACK_TEST
	if (dp_test_crash_after == 1) return false;
#endif
	if (!rename(NEW_DIR, BBP_DATA_CURRENT_DIR)) return true;
	if (have_current && absent(BBP_DATA_CURRENT_DIR)) rename(BBP_DATA_PREVIOUS_DIR, BBP_DATA_CURRENT_DIR);
	if (parked && absent(BBP_DATA_PREVIOUS_DIR)) rename(RETIRED, BBP_DATA_PREVIOUS_DIR);
	return false;
}

static bool validation_yield(void) { return now_ms() >= validate_until; }

static enum bb_cheatdb_check validate_cheat(candidate *c, enum dp_kind kind)
{
	static const char *const types[] = {"p", "c", "gn"
#ifdef BB_CHEAT_EXTENDED_KEY
 , "nr"
#endif
 };
	char path[DP_PATH_MAX];
	snprintf(path, sizeof(path), NEW_DIR "/%s", file_for(kind));
	return bb_cheatdb_verify(path, types[kind], kind == DP_PS1 ? 0 :
#ifdef BB_CHEAT_EXTENDED_KEY
  kind == DP_NES ? 16 :
#endif
  4, &c->cursor, validation_yield);
}

static bool validate_cheats(candidate *c, enum dp_result *result)
{
	validate_until = now_ms() + VALIDATE_SLICE_MS;
	while (c->section < c->next.count) {
		const dp_section *s = &c->next.sections[c->section];
		enum dp_kind kind = dp_section_kind(s);
		if (kind < DP_SETTINGS && supported(s, kind)) {
			enum bb_cheatdb_check check = validate_cheat(c, kind);
			if (check == BB_CHEATDB_MORE) return false;
			if (check != BB_CHEATDB_VALID) {
				*result = check == BB_CHEATDB_IO ? DP_IO : DP_DAMAGE;
				return true;
			}
#if defined(BB_DATAPACK_FIXTURE) || defined(BB_RESIDENT_MODULE_BUILD)
			if (fixture_enabled) log_printf("data pack: verified %s\n", s->name);
#endif
		}
		c->section++;
		c->cursor = (bb_cheatdb_cursor){0};
		if (validation_yield()) return false;
	}
	return true;
}

void datapack_poll(void)
{
	candidate *c = __atomic_load_n(&pending, __ATOMIC_ACQUIRE);
	if (!c) return;
	enum dp_result result = DP_OK;
	if (!validate_cheats(c, &result)) return;

	bool installed = result == DP_OK && install();
#ifdef DATAPACK_TEST
	if (!installed && dp_test_crash_after >= 0) return;
#endif
	unsigned done;
	if (installed) {
		unsigned current = cheat_mask(&c->next);
		bb_cheatdb_set_packs(current, current ? c->prior_cheats : 0);
		game_presets_publish(c->settings, CURRENT_SETTINGS);
		log_printf("data pack: installed pack %u (%s)\n", c->next.pack, c->next.date);
		done = CHECK_INSTALLED;
	} else {
		game_presets_discard(c->settings);
		done = result == DP_DAMAGE ? CHECK_REFUSED + c->next.pack : CHECK_FAILED;
	}
	__atomic_store_n(&completed, done, __ATOMIC_RELEASE);
	free(c);
	__atomic_store_n(&pending, NULL, __ATOMIC_RELEASE);
}

void datapack_pause_validation(void)
{
	candidate *c = __atomic_load_n(&pending, __ATOMIC_ACQUIRE);
	if (!c) return;
	bb_cheatdb_close(&c->cursor.db);
	if (c->settings) {
		/* A game launch should not keep a second preset index on the heap. */
		game_presets_discard(c->settings);
		free(c);
		__atomic_store_n(&pending, NULL, __ATOMIC_RELEASE);
		__atomic_store_n(&check_status,DP_CHECK_WAITING,__ATOMIC_RELEASE);
	}
}

#ifdef BB_RESIDENT_MODULE_BUILD
const bb_datapack_api resident_datapack_api = {
	.init = mod_datapack_init,
	.due = datapack_due,
	.work = datapack_work,
	.poll = datapack_poll,
	.pause_validation = datapack_pause_validation,
	.check_status = datapack_check_status,
};
#endif
#endif
