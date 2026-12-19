/* One-time adoption of disposable files from cards using the old paths.
 * Boot performs only O(1) singleton moves; per-file directory migration runs
 * cooperatively after boot in bounded batches without mutating open directories. */
#include "app_paths.h"
#include "bb_registry.h"
#include "bb_storage_module.h"
#include "cold_code.h"
#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#ifdef BB_USE_RESIDENT_MODULE
#include "resident_module.h"
BB_MENU_OBJECT_TEXT_CONST;
#endif

#ifndef BB_RESIDENT_MODULE_BUILD
static int *storage_errno(void) { return &errno; }

static const bb_storage_io storage_io = {
	.error = storage_errno,
	.format = snprintf,
	.make_dir = mkdir,
	.stat_file = stat,
	.rename_file = rename,
	.open_dir = opendir,
	.read_dir = readdir,
	.close_dir = closedir,
	.open_file = fopen,
	.read_file = fread,
	.file_end = feof,
	.file_error = ferror,
	.close_file = fclose,
	.extension = bb_system_extension,
	.path = bbp_path,
	.realloc_mem = realloc,
	.free_mem = free,
};
#endif

#ifndef BB_USE_RESIDENT_MODULE
#ifdef BB_RESIDENT_MODULE_BUILD
#define STORAGE_PREPARE mod_storage_prepare
#define STORAGE_PENDING mod_storage_pending
#define STORAGE_FINISH_BG mod_storage_finish_bg
#else
#define STORAGE_PREPARE storage_prepare
#define STORAGE_PENDING storage_pending_state
#define STORAGE_FINISH_BG storage_finish_bg
static
#endif
bool STORAGE_PREPARE(const bb_storage_io *io, const bb_system_t *const *systems, unsigned count);
#ifndef BB_RESIDENT_MODULE_BUILD
static
#endif
bool STORAGE_PENDING(void);
#ifndef BB_RESIDENT_MODULE_BUILD
static
#endif
bb_storage_result STORAGE_FINISH_BG(bool (*should_stop)(void));

static const bb_storage_io *saved_io;
static const bb_system_t *const *saved_systems;
static unsigned saved_count;
static bool saved_pending;
static bool verify_dry;   /* the final check: adopt_cache only says whether a file would move */

enum {
	SIG_PCV2 = 0,
	SIG_SPK2 = 1,
	SIG_SLG3 = 2,
	SIG_SLG2 = 3,
	SIG_SLG2_NONE = 4,
	SIG_NONE = -1,
	CAND_REGULAR = 1u << 7,
	BATCH_MAX_FILES = 64,
	BATCH_MAX_BYTES = 8192,
};

static const char *const cover_signatures[] = {
	"PCV2", "SPK2", "SLG3", "SLG2", "SLG2 "
};

typedef struct {
	char *data;
	size_t len, cap;
	unsigned count;
} cand_batch;

static bool batch_can_fit(const cand_batch *batch, const char *name)
{
	if (batch->count >= BATCH_MAX_FILES) return false;
	size_t need = batch->len + 1 + strlen(name) + 1;
	return batch->count == 0 || need <= BATCH_MAX_BYTES;
}

static bool batch_push(const bb_storage_io *io, cand_batch *batch, uint8_t flags, const char *name)
{
	size_t n = strlen(name);
	size_t need = batch->len + 1 + n + 1;
	if (need > batch->cap) {
		if (!io->realloc_mem) return false;
		size_t cap = batch->cap ? batch->cap : 2048;
		while (cap < need) cap *= 2;
		if (cap > BATCH_MAX_BYTES && need <= BATCH_MAX_BYTES) cap = BATCH_MAX_BYTES;
		char *grown = io->realloc_mem(batch->data, cap);
		if (!grown) return false;
		batch->data = grown;
		batch->cap = cap;
	}
	batch->data[batch->len] = (char)flags;
	memcpy(batch->data + batch->len + 1, name, n + 1);
	batch->len = need;
	batch->count++;
	return true;
}

static void batch_free(const bb_storage_io *io, cand_batch *batch)
{
	if (batch->data && io->free_mem) io->free_mem(batch->data);
	batch->data = NULL;
	batch->len = batch->cap = 0;
	batch->count = 0;
}

static bool child_path(const bb_storage_io *io, char path[PATH_LEN], const char *dir, const char *name)
{
	int length = io->format(path, PATH_LEN, "%s/%s", dir, name);
	return length >= 0 && length < PATH_LEN;
}

static bool make_dir(const bb_storage_io *io, const char *path)
{
	struct stat st;
	return !io->make_dir(path, 0777) || ((*io->error()) == EEXIST && !io->stat_file(path, &st) && S_ISDIR(st.st_mode));
}

/* The SD stdio adapter can report the end of a FAT directory as ENOENT. */
static bool end_of_directory(const bb_storage_io *io)
{
#if defined(__3DS__) || defined(__arm__)
	if ((*io->error()) == ENOENT) return true;
#endif
	return (*io->error()) == 0;
}

static int file_signature_check(const bb_storage_io *io, const char *from, const char *signature)
{
	char magic[8];
	FILE *f = io->open_file(from, "rb");
	if (!f) return (*io->error()) == ENOENT ? 0 : -1;
	size_t length = strlen(signature);
	size_t got = io->read_file(magic, 1, length, f);
	bool ok = !io->file_error(f);
	if (io->close_file(f)) ok = false;
	if (!ok) return -1;
	return (got == length && !memcmp(magic, signature, length)) ? 1 : 0;
}

/* Existing destinations always take precedence, including when FAT aliases a path
 * or a concurrent cover worker writes a fresh file mid-migration.
 * Returns true on clean handling (moved, occupied, or unmovable); *moved indicates
 * whether from was actually renamed to to. */
static bool adopt_cache(const bb_storage_io *io, const char *from, const char *to, const char *signature,
	bool listed_regular, const char *lazy_dir, bool *lazy_ready, bool *occupied, bool *moved)
{
	struct stat st;
	*occupied = false;
	if (moved) *moved = false;
	if (!io->stat_file(to, &st)) {
		*occupied = true;
		return true;
	}
	if ((*io->error()) != ENOENT) return false;
	if (!listed_regular) {
		if (io->stat_file(from, &st)) return (*io->error()) == ENOENT;
		if (!S_ISREG(st.st_mode)) return true;
	}
	if (signature) {
		int match = file_signature_check(io, from, signature);
		if (match <= 0) return match == 0;
		/* Re-check destination right before rename so a concurrent writer is not overwritten. */
		if (!io->stat_file(to, &st)) {
			*occupied = true;
			return true;
		}
		if ((*io->error()) != ENOENT) return false;
	}
	if (verify_dry) {
		if (moved) *moved = true;
		return true;
	}
	if (lazy_dir && !*lazy_ready) {
		*lazy_ready = make_dir(io, lazy_dir);
		if (!*lazy_ready) return false;
	}
	if (!io->rename_file(from, to)) {
		if (moved) *moved = true;
		return true;
	}
	return (*io->error()) == ENOENT;
}

static bool move_cache(const bb_storage_io *io, const char *from, const char *to, bool *moved)
{
	bool occupied;
	return adopt_cache(io, from, to, NULL, false, NULL, NULL, &occupied, moved);
}

static bool move_recovery(const bb_storage_io *io, const char *old, const char *now, const char *signature,
	const char *lazy_dir)
{
	bool occupied = false, dst_ready = !lazy_dir;
	if (!adopt_cache(io, old, now, signature, false, lazy_dir, &dst_ready, &occupied, NULL)) return false;
	if (occupied) return true;  /* an existing primary keeps its own recovery family */
	static const char *const suffixes[] = {".bak", ".tmp"};
	char from[PATH_LEN], to[PATH_LEN];
	for (unsigned i = 0; i < sizeof suffixes / sizeof *suffixes; i++) {
		int a = io->format(from, sizeof from, "%s%s", old, suffixes[i]);
		int b = io->format(to, sizeof to, "%s%s", now, suffixes[i]);
		if (a < 0 || a >= (int)sizeof from || b < 0 || b >= (int)sizeof to ||
		    !adopt_cache(io, from, to, signature, false, lazy_dir, &dst_ready, &occupied, NULL))
			return false;
	}
	return true;
}

/* Only application-created formats in the mixed cover folders. In particular
 * there is no signature for the old raw textures, so their reader stays on
 * the original path, as does the reader for user PNGs. */
static int cover_signature_id(const char *name)
{
	size_t n = strlen(name);
	if (n >= 4 && !strcasecmp(name + n - 4, ".cv2")) return SIG_PCV2;
	if (!strcasecmp(name, "spines.pk")) return SIG_SPK2;
	if (strspn(name, "0123456789abcdefABCDEF") != 16) return SIG_NONE;
	if (!strcasecmp(name + 16, ".slg3")) return SIG_SLG3;
	if (!strcasecmp(name + 16, ".slg2")) return SIG_SLG2;
	if (!strcasecmp(name + 16, ".slg2-none")) return SIG_SLG2_NONE;
	return SIG_NONE;
}

static int entry_cover_signature(const char *d_name)
{
	char stem[PATH_LEN];
	const char *name = d_name;
	size_t n = strlen(name);
	if (n >= sizeof stem) return SIG_NONE;
	if (n > 4 && (!strcasecmp(name + n - 4, ".bak") || !strcasecmp(name + n - 4, ".tmp"))) {
		memcpy(stem, name, n - 4);
		stem[n - 4] = 0;
		name = stem;
	}
	return cover_signature_id(name);
}

/* `left` is how many matching entries earlier batches left in place (destination exists, wrong signature): the scan
 * starts after them. Moved entries vanish from the directory and the rest keep their order, so the first `left`
 * matches are exactly those, whatever their number; no list of them is kept. */
static bool collect_cover_batch(const bb_storage_io *io, const char *old, unsigned left,
	cand_batch *batch, bool (*should_stop)(void), bool *stopped, bool *more, bool *dir_missing)
{
	batch->len = 0;
	batch->count = 0;
	*more = false;
	*dir_missing = false;
	DIR *dir = io->open_dir(old);
	if (!dir) {
		*dir_missing = (*io->error()) == ENOENT;
		return *dir_missing;
	}
	bool ok = true;
	unsigned scanned = 0, matched = 0;
	for (;;) {
		if (should_stop && (scanned++ & 63u) == 0 && should_stop()) { *stopped = true; break; }
		(*io->error()) = 0;
		struct dirent *entry = io->read_dir(dir);
		if (!entry) { ok = end_of_directory(io) && ok; break; }
		if (entry->d_type != DT_REG && entry->d_type != DT_UNKNOWN) continue;
		int sig = entry_cover_signature(entry->d_name);
		if (sig == SIG_NONE || matched++ < left) continue;
		if (!batch_can_fit(batch, entry->d_name)) {
			*more = true;
			break;
		}
		uint8_t flags = (uint8_t)sig | (entry->d_type == DT_REG ? CAND_REGULAR : 0);
		if (!batch_push(io, batch, flags, entry->d_name)) { ok = false; break; }
	}
	if (io->close_dir(dir)) ok = false;
	return ok;
}

static bool migrate_covers(const bb_storage_io *io, const char *old, const char *covers, const char *shelf,
	bool folders_ready, bool (*should_stop)(void), bool *stopped)
{
	cand_batch batch = {0};
	unsigned left = 0;
	bool ok = true, covers_ready = folders_ready, shelf_ready = folders_ready;
	for (;;) {
		bool more = false, missing = false;
		bool scan_ok = collect_cover_batch(io, old, left, &batch, should_stop, stopped, &more, &missing);
		if (!scan_ok) ok = false;
		if (missing || *stopped || !batch.count) break;
		for (size_t off = 0; off < batch.len; ) {
			if (should_stop && should_stop()) { *stopped = true; break; }
			uint8_t flags = (uint8_t)batch.data[off];
			const char *name = batch.data + off + 1;
			off += 1 + strlen(name) + 1;
			int sig = flags & 0x7f;
			bool texture = sig == SIG_PCV2;
			const char *dst = texture ? covers : shelf;
			bool *ready = texture ? &covers_ready : &shelf_ready;
			char from[PATH_LEN], to[PATH_LEN];
			bool occupied = false, moved = false;
			bool step_ok = child_path(io, from, old, name) && child_path(io, to, dst, name) &&
			               adopt_cache(io, from, to, cover_signatures[sig], (flags & CAND_REGULAR) != 0,
			                           dst, ready, &occupied, &moved);
			if (!step_ok) ok = false;
			if (!moved) left++;
		}
		if (*stopped || !scan_ok || !more) break;
	}
	batch_free(io, &batch);
	return ok;
}

static bool migrate_system_covers(const bb_storage_io *io, const char *system,
	bool (*should_stop)(void), bool *stopped)
{
	char old[PATH_LEN], covers[PATH_LEN], shelf[PATH_LEN];
	if (!child_path(io, old, BBP_COVERS_DIR, system) ||
	    !child_path(io, covers, BBP_COVER_CACHE_DIR, system) ||
	    !child_path(io, shelf, BBP_SHELF_DIR, system)) return false;
	return migrate_covers(io, old, covers, shelf, false, should_stop, stopped);
}

/* What the app folder shows, from one listing (names compare without case: FAT). */
enum { ROOT_INDEX = 1, ROOT_TXT = 2, ROOT_COVERS = 4, ROOT_CACHE = 8, ROOT_SAVES = 16,
	ROOT_BIOS = 32, ROOT_STATES = 64, ROOT_LOGS = 128, ROOT_ALL = 255 };
enum { LISTED_MAX = 64 };   /* a folder with more entries is not listed for a few names: those are probed one by one */

static bool name_family(const char *name, const char *base)
{
	size_t n = strlen(base);
	return !strncasecmp(name, base, n) && (!name[n] || !strcasecmp(name + n, ".bak") || !strcasecmp(name + n, ".tmp"));
}

/* One pass over the app folder instead of a probe per name that is not there. On FAT Cache and cache already identify
 * the same directory; on a case-sensitive SD backend the known cache entries are migrated individually (*split: both
 * names are there; *lower: the old lower-case name is). false: no listing (the folder is missing or cannot be read): *seen says everything may be there. */
static bool scan_root(const bb_storage_io *io, unsigned *seen, bool *split, bool *lower)
{
	*seen = ROOT_ALL;
	*split = *lower = false;
	DIR *dir = io->open_dir(BBP_ROOT);
	if (!dir) return false;
	unsigned names = 0, found = 0;
	struct dirent *entry;
	while (((*io->error()) = 0, (entry = io->read_dir(dir)))) {
		const char *n = entry->d_name;
		if (!strcmp(n, BBP_CACHE_NAME)) found |= 1;
		if (!strcmp(n, BBP_LEGACY_CACHE_NAME)) found |= 2;
		if (name_family(n, "library-index")) names |= ROOT_INDEX;
		else if (name_family(n, "library.txt")) names |= ROOT_TXT;
		else if (!strcasecmp(n, "covers")) names |= ROOT_COVERS;
		else if (!strcasecmp(n, BBP_CACHE_NAME)) names |= ROOT_CACHE;
		/* The folders a start makes count as there only by their exact spelling: on a case-sensitive card (an emulator
		 * player's PC-made `logs`) the later open needs the canonical one, so the mkdir is made as before; on the
		 * console's FAT it is one request that answers "exists". */
		else if (!strcmp(n, "saves")) names |= ROOT_SAVES;
		else if (!strcmp(n, BBP_BIOS_SUFFIX + 1)) names |= ROOT_BIOS;
		else if (!strcmp(n, "states")) names |= ROOT_STATES;
		else if (!strcmp(n, "Logs")) names |= ROOT_LOGS;
	}
	bool ok = end_of_directory(io);
	if (io->close_dir(dir)) ok = false;
	if (!ok) return false;
	*seen = names;
	*split = found == 3;
	*lower = (found & 2) != 0;
	return true;
}

/* Which of `bases` (a file, its .bak or .tmp) are in `dir`: a bit each. A folder that is not there answers none; one too
 * long to list, or unreadable, answers all (the caller probes each name as before). */
static unsigned listed_families(const bb_storage_io *io, const char *dir, const char *const *bases, unsigned count)
{
	unsigned all = (1u << count) - 1, found = 0, entries = 0;
	DIR *d = io->open_dir(dir);
	if (!d) return (*io->error()) == ENOENT ? 0 : all;
	bool ok = true;
	struct dirent *entry;
	while (((*io->error()) = 0, (entry = io->read_dir(d)))) {
		if (++entries > LISTED_MAX) { ok = false; break; }
		for (unsigned i = 0; i < count; i++)
			if (name_family(entry->d_name, bases[i])) found |= 1u << i;
	}
	if (ok) ok = end_of_directory(io);
	if (io->close_dir(d)) ok = false;
	return ok ? found : all;
}

/* The app folder and the 3ds folder above it, on a card that has neither. */
static void make_root(const bb_storage_io *io)
{
	if (!io->make_dir(BBP_ROOT, 0777)) return;
	if ((*io->error()) == ENOENT) {
		io->make_dir(BBP_PARENT_DIR, 0777);
		io->make_dir(BBP_ROOT, 0777);
	}
}

/* The folders every start needs, made only where the listing did not show them (none on a second start). */
static void make_start_dirs(const bb_storage_io *io, unsigned have)
{
	if (!(have & ROOT_BIOS)) io->make_dir(BBP_BIOS_DIR, 0777);
	if (!(have & ROOT_SAVES)) io->make_dir(BBP_SAVES_DIR, 0777);
	if (!(have & ROOT_STATES)) io->make_dir(BBP_STATES_DIR, 0777);
	if (!(have & ROOT_LOGS)) io->make_dir(BBP_LOGS_DIR, 0777);
}

/* Extracts are named by the FNV-1a of their complete metadata record.
 * A ROM without its matching record might be a player's own file. */
static bool extract_matches(const bb_storage_io *io, const char *path, const char *stem)
{
	FILE *f = io->open_file(path, "rb");
	if (!f) return false;
	uint8_t bytes[1400];
	size_t n = io->read_file(bytes, 1, sizeof bytes, f);
	bool ok = n && io->file_end(f) && !io->file_error(f);
	if (io->close_file(f) || !ok) return false;
	uint64_t hash = UINT64_C(14695981039346656037);
	for (size_t i = 0; i < n; i++)
		hash = (hash ^ bytes[i]) * UINT64_C(1099511628211);
	char name[17];
	io->format(name, sizeof name, "%016llx", (unsigned long long)hash);
	return !strncmp(stem, name, 16);
}

static bool move_extract(const bb_storage_io *io, const char *old, const char *dst, const char *name,
	const bb_system_t *system, bool *ready, bool *moved)
{
	char rom[48], from[PATH_LEN], to[PATH_LEN];
	*moved = false;
	size_t n = strlen(name);
	if (n < 22 || n - 5 >= sizeof rom || strcmp(name + n - 5, ".meta")) return true;
	memcpy(rom, name, n - 5);
	rom[n - 5] = 0;
	if (!io->extension(system, rom)) return true;
	if (!child_path(io, from, old, name) || !extract_matches(io, from, name)) return true;
	if (!*ready) *ready = verify_dry || make_dir(io, dst);
	bool rom_moved = false, meta_moved = false;
	if (!*ready || !child_path(io, from, old, rom) || !child_path(io, to, dst, rom) ||
	    !move_cache(io, from, to, &rom_moved)) return false;
	if (!child_path(io, from, old, name) || !child_path(io, to, dst, name) ||
	    !move_cache(io, from, to, &meta_moved)) return false;
	*moved = meta_moved;
	return true;
}

static bool fingerprint_name(const char *ext)
{
	return !strcmp(ext, ".hint-v2") || !strcmp(ext, ".hint-v2.bak") ||
	       !strcmp(ext, ".peers-v1") || !strcmp(ext, ".crc-fletcher64");
}

static bool cart_candidate(const char *name, bool identity)
{
	if (strspn(name, "0123456789abcdef") != 16) return false;
	if (identity) return fingerprint_name(name + 16);
	size_t n = strlen(name);
	return n >= 22 && !strcmp(name + n - 5, ".meta");
}

static bool collect_cart_batch(const bb_storage_io *io, const char *old, bool identity,
	unsigned left, cand_batch *batch, bool (*should_stop)(void),
	bool *stopped, bool *more, bool *dir_missing)
{
	batch->len = 0;
	batch->count = 0;
	*more = false;
	*dir_missing = false;
	DIR *dir = io->open_dir(old);
	if (!dir) {
		*dir_missing = (*io->error()) == ENOENT;
		return *dir_missing;
	}
	bool ok = true;
	unsigned scanned = 0, matched = 0;
	for (;;) {
		if (should_stop && (scanned++ & 63u) == 0 && should_stop()) { *stopped = true; break; }
		(*io->error()) = 0;
		struct dirent *entry = io->read_dir(dir);
		if (!entry) { ok = end_of_directory(io) && ok; break; }
		if (!cart_candidate(entry->d_name, identity)) continue;
		if (matched++ < left) continue;
		if (!batch_can_fit(batch, entry->d_name)) {
			*more = true;
			break;
		}
		if (!batch_push(io, batch, 0, entry->d_name)) { ok = false; break; }
	}
	if (io->close_dir(dir)) ok = false;
	return ok;
}

static bool migrate_cart_cache(const bb_storage_io *io, const bb_system_t *system, bool identity,
	bool (*should_stop)(void), bool *stopped)
{
	char old[PATH_LEN], dst[PATH_LEN];
	int a = io->format(old, sizeof old, BBP_LEGACY_CART_CACHE_FMT, system->id, identity ? BBP_CART_ID_DIR_SUFFIX : "");
	int b = io->path(dst, sizeof dst, identity ? BBP_ID_CACHE_DIR : BBP_ROM_CACHE_DIR,
		BBP_GAME(system->id, NULL), 0, NULL);
	if (a < 0 || a >= (int)sizeof old || b < 0 || b >= (int)sizeof dst) return false;
	cand_batch batch = {0};
	unsigned left = 0;
	bool ok = true, dst_ready = false;
	for (;;) {
		bool more = false, missing = false;
		bool scan_ok = collect_cart_batch(io, old, identity, left, &batch, should_stop, stopped, &more, &missing);
		if (!scan_ok) ok = false;
		if (missing || *stopped || !batch.count) break;
		for (size_t off = 0; off < batch.len; ) {
			if (should_stop && should_stop()) { *stopped = true; break; }
			const char *name = batch.data + off + 1;
			off += 1 + strlen(name) + 1;
			bool moved = false, step_ok;
			if (!identity) {
				step_ok = move_extract(io, old, dst, name, system, &dst_ready, &moved);
			} else {
				char from[PATH_LEN], to[PATH_LEN];
				if (!dst_ready) dst_ready = make_dir(io, dst);
				step_ok = dst_ready && child_path(io, from, old, name) &&
				          child_path(io, to, dst, name) && move_cache(io, from, to, &moved);
			}
			if (!step_ok) ok = false;
			if (!moved) left++;
		}
		if (*stopped || !scan_ok || !more) break;
	}
	batch_free(io, &batch);
	return ok;
}

/* `seen` (scan_root): the old names are probed only where the listing shows their folder, so a card that never had the
 * old layout costs one listing of each folder it has, not a failed probe per name. */
static bool move_singletons(const bb_storage_io *io, const bb_system_t *const *systems, unsigned count, unsigned seen)
{
	static const char *const picture_names[] = {"last-picture.thm"};
	static const char *const shelf_names[] = {"shelf-boxes.dat", "shelf-grain-1.l8"};
	unsigned picture = (seen & ROOT_SAVES) ? listed_families(io, BBP_SAVES_DIR, picture_names, 1) : 0;
	unsigned shelf = (seen & ROOT_CACHE) ? listed_families(io, BBP_LEGACY_CACHE_DIR, shelf_names, 2) : 0;
	bool ok = true;
	if (seen & ROOT_INDEX) ok = move_recovery(io, BBP_LEGACY_LIBRARY_INDEX, BBP_LIBRARY_INDEX_FILE, NULL, NULL) && ok;
	if (seen & ROOT_TXT) ok = move_recovery(io, BBP_LEGACY_LIBRARY_TXT, BBP_LIBRARY_TXT_FILE, NULL, NULL) && ok;
	if (picture & 1) ok = move_recovery(io, BBP_LEGACY_LAST_PICTURE, BBP_LAST_PICTURE_FILE, "BBLP", NULL) && ok;
	if (shelf & 1) ok = move_recovery(io, BBP_LEGACY_SHELF_BOXES, BBP_SHELF_BOXES_FILE, NULL, NULL) && ok;
	if (shelf & 2) ok = move_recovery(io, BBP_LEGACY_SHELF_GRAIN, BBP_SHELF_GRAIN_FILE, NULL, NULL) && ok;
	if (!(seen & ROOT_COVERS)) return ok;
	ok = move_recovery(io, BBP_LEGACY_COVERS_STATE, BBP_COVERS_STATE_FILE, "#boxart ", NULL) && ok;
	ok = move_recovery(io, BBP_LEGACY_COVERS_THUMBS, BBP_COVERS_THUMBS_FILE, "PTH1", NULL) && ok;
	ok = move_recovery(io, BBP_COVERS_DIR "/spines.pk", BBP_SHELF_DIR "/spines.pk", "SPK2", NULL) && ok;
	for (unsigned i = 0; i < count; i++) {
		char old_dir[PATH_LEN], dst_dir[PATH_LEN], old_file[PATH_LEN], dst_file[PATH_LEN];
		if (!child_path(io, old_dir, BBP_COVERS_DIR, systems[i]->id) ||
		    !child_path(io, dst_dir, BBP_SHELF_DIR, systems[i]->id) ||
		    !child_path(io, old_file, old_dir, "spines.pk") ||
		    !child_path(io, dst_file, dst_dir, "spines.pk")) {
			ok = false;
			continue;
		}
		ok = move_recovery(io, old_file, dst_file, "SPK2", dst_dir) && ok;
	}
	return ok;
}

static bool ensure_base_dirs(const bb_storage_io *io)
{
	return make_dir(io, BBP_CACHE_DIR) && make_dir(io, BBP_SHELF_DIR) &&
	       make_dir(io, BBP_COVER_CACHE_DIR) && make_dir(io, BBP_LOGOS_DIR);
}

bool STORAGE_PREPARE(const bb_storage_io *io, const bb_system_t *const *systems, unsigned count)
{
	saved_io = io;
	saved_systems = systems;
	saved_count = count;
	/* One listing of the app folder (made first on a card without it) says which folders to make and which old files
	 * can exist: a start that finds the layout stamped has done two calls. */
	unsigned seen;
	bool split_cache, lower;
	bool listed = scan_root(io, &seen, &split_cache, &lower);
	if (!listed) {
		make_root(io);
		listed = scan_root(io, &seen, &split_cache, &lower);
	}
	make_start_dirs(io, listed ? seen : 0);
	/* A root listing that failed says nothing about a split cache: never stamp on it, as before the listing was shared. */
	bool ok = listed;
	struct stat st;
	if (!io->stat_file(BBP_STORAGE_STAMP_DIR, &st)) {
		__atomic_store_n(&saved_pending, false, __ATOMIC_RELEASE);
		return false;
	}
	if ((*io->error()) != ENOENT || !ensure_base_dirs(io)) {
		__atomic_store_n(&saved_pending, true, __ATOMIC_RELEASE);
		return false;
	}

	ok = move_singletons(io, systems, count, seen) && ok;
	/* Cache now exists (made above): whether it and an old lower-case cache are two folders is for a listing taken after,
	 * and only a card that names the old one needs it. */
	split_cache = false;
	if (lower) {
		unsigned again;
		bool dummy;
		ok = scan_root(io, &again, &split_cache, &dummy) && ok;
	}
	bool has_covers = false;
	if (seen & ROOT_COVERS) {
		if (!io->stat_file(BBP_COVERS_DIR, &st)) has_covers = S_ISDIR(st.st_mode);
		else if ((*io->error()) != ENOENT) ok = false;
	}

	bool pending = !(ok && !has_covers && !split_cache && make_dir(io, BBP_STORAGE_STAMP_DIR));
	__atomic_store_n(&saved_pending, pending, __ATOMIC_RELEASE);
	/* A complete listing with neither Cache nor a legacy index rules out both
	 * index names, even after migration. Otherwise the caller checks them. */
	return listed && !(seen & (ROOT_CACHE | ROOT_INDEX));
}

bool STORAGE_PENDING(void)
{
	return __atomic_load_n(&saved_pending, __ATOMIC_ACQUIRE);
}

/* The final check before the stamp: one plain pass over an old folder, nothing renamed and no positional skip (the
 * batches above skip by count, which an entry that vanished meanwhile would throw off). *found: a file there could
 * still move, so the migration is not finished. */
static bool verify_folder(const bb_storage_io *io, const char *old, const bb_system_t *system, int kind,
	const char *covers, const char *shelf,   /* kind 0: where covers and shelf files go; 1, 2: covers is the cache folder */ bool (*should_stop)(void), bool *stopped, bool *found)
{
	DIR *dir = io->open_dir(old);
	if (!dir) return (*io->error()) == ENOENT;
	bool ok = true, ready = true;
	unsigned scanned = 0;
	verify_dry = true;
	for (; !*found; ) {
		if (should_stop && (scanned++ & 63u) == 0 && should_stop()) { *stopped = true; break; }
		(*io->error()) = 0;
		struct dirent *entry = io->read_dir(dir);
		if (!entry) { ok = end_of_directory(io) && ok; break; }
		char from[PATH_LEN], to[PATH_LEN];
		bool occupied = false, moved = false, step_ok = true;
		if (kind == 0) {   /* covers and shelf files */
			if (entry->d_type != DT_REG && entry->d_type != DT_UNKNOWN) continue;
			int sig = entry_cover_signature(entry->d_name);
			if (sig == SIG_NONE) continue;
			step_ok = child_path(io, from, old, entry->d_name) &&
			          child_path(io, to, sig == SIG_PCV2 ? covers : shelf, entry->d_name) &&
			          adopt_cache(io, from, to, cover_signatures[sig], entry->d_type == DT_REG, NULL, &ready, &occupied, &moved);
		} else if (cart_candidate(entry->d_name, kind == 2)) {   /* 1: extracts, 2: identity records */
			if (kind == 2) {
				step_ok = child_path(io, from, old, entry->d_name) && child_path(io, to, covers, entry->d_name) &&
				          move_cache(io, from, to, &moved);
			} else {
				step_ok = move_extract(io, old, covers, entry->d_name, system, &ready, &moved);
			}
		}
		if (!step_ok) ok = false;
		if (moved) *found = true;
	}
	verify_dry = false;
	if (io->close_dir(dir)) ok = false;
	return ok;
}

static bool verify_all(const bb_storage_io *io, const bb_system_t *const *systems, unsigned count, bool split_cache,
	bool (*should_stop)(void), bool *stopped, bool *found)
{
	bool ok = verify_folder(io, BBP_COVERS_DIR, NULL, 0, BBP_COVER_CACHE_DIR, BBP_SHELF_DIR, should_stop, stopped, found);
	for (unsigned i = 0; ok && !*stopped && !*found && i < count; i++) {
		const bb_system_t *system = systems[i];
		char old[PATH_LEN], covers[PATH_LEN], shelf[PATH_LEN];
		if (!child_path(io, old, BBP_COVERS_DIR, system->id) || !child_path(io, covers, BBP_COVER_CACHE_DIR, system->id) ||
		    !child_path(io, shelf, BBP_SHELF_DIR, system->id)) return false;
		ok = verify_folder(io, old, NULL, 0, covers, shelf, should_stop, stopped, found);
		for (int identity = 0; split_cache && ok && !*stopped && !*found && identity < 2; identity++) {
			int a = io->format(old, sizeof old, BBP_LEGACY_CART_CACHE_FMT, system->id, identity ? BBP_CART_ID_DIR_SUFFIX : "");
			int b = io->path(covers, sizeof covers, identity ? BBP_ID_CACHE_DIR : BBP_ROM_CACHE_DIR,
				BBP_GAME(system->id, NULL), 0, NULL);
			if (a < 0 || a >= (int)sizeof old || b < 0 || b >= (int)sizeof covers) return false;
			ok = verify_folder(io, old, system, identity ? 2 : 1, covers, NULL, should_stop, stopped, found);
		}
	}
	return ok;
}

bb_storage_result STORAGE_FINISH_BG(bool (*should_stop)(void))
{
	if (!__atomic_load_n(&saved_pending, __ATOMIC_ACQUIRE)) return BB_STORAGE_DONE;
	const bb_storage_io *io = saved_io;
	const bb_system_t *const *systems = saved_systems;
	unsigned count = saved_count;
	if (!io) return BB_STORAGE_ERROR;
	struct stat st;
	if (!io->stat_file(BBP_STORAGE_STAMP_DIR, &st)) {
		__atomic_store_n(&saved_pending, false, __ATOMIC_RELEASE);
		return BB_STORAGE_DONE;
	}
	if ((*io->error()) != ENOENT || !ensure_base_dirs(io)) return BB_STORAGE_ERROR;
	if (should_stop && should_stop()) return BB_STORAGE_PAUSED;

	unsigned seen;
	bool split_cache, lower;
	bool listed = scan_root(io, &seen, &split_cache, &lower);
	bool ok = move_singletons(io, systems, count, seen) && listed;   /* an unreadable root is an error, not a clean pass */
	bool stopped = false;
	if (should_stop && should_stop()) return BB_STORAGE_PAUSED;
	ok = migrate_covers(io, BBP_COVERS_DIR, BBP_COVER_CACHE_DIR, BBP_SHELF_DIR, true, should_stop, &stopped) && ok;
	for (unsigned i = 0; !stopped && i < count; i++) {
		const bb_system_t *system = systems[i];
		ok = migrate_system_covers(io, system->id, should_stop, &stopped) && ok;
		if (split_cache && !stopped) {
			ok = migrate_cart_cache(io, system, false, should_stop, &stopped) && ok;
			if (!stopped) ok = migrate_cart_cache(io, system, true, should_stop, &stopped) && ok;
		}
	}
	if (stopped) return BB_STORAGE_PAUSED;
	if (!ok) return BB_STORAGE_ERROR;
	bool movable = false;
	ok = verify_all(io, systems, count, split_cache, should_stop, &stopped, &movable);
	if (stopped) return BB_STORAGE_PAUSED;
	if (movable) return BB_STORAGE_ERROR;   /* something could still move (a folder changed meanwhile): no stamp, next start */
	if (!ok || !make_dir(io, BBP_STORAGE_STAMP_DIR)) return BB_STORAGE_ERROR;
	__atomic_store_n(&saved_pending, false, __ATOMIC_RELEASE);
	return BB_STORAGE_DONE;
}

#endif

#ifndef BB_RESIDENT_MODULE_BUILD
bool bbp_storage_prepare(void)
{
#ifdef BB_USE_RESIDENT_MODULE
	const bb_resident_exports *api = bb_resident_exports_get();
	return api->storage_prepare(&storage_io, bb_systems, bb_system_count);
#else
	return storage_prepare(&storage_io, bb_systems, bb_system_count);
#endif
}

#ifndef BB_USE_RESIDENT_MODULE
bool bbp_storage_migration_pending(void)
{
	return storage_pending_state();
}

bb_storage_result bbp_storage_finish_background(bool (*should_stop)(void))
{
	return storage_finish_bg(should_stop);
}
#endif
#endif
