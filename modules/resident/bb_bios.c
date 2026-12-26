/* GPL-2.0-or-later. The BIOS catalogue (bb_bios.h): what the player's BIOS folder holds, by content, remembered in
 * config/firmware-index so a launch opens no BIOS file to find out. */
#include "bb_bios.h"
#include "bb_paths.h"
#include "config_scope.h"
#include "safefile.h"
#include "cold_code.h"
#include "ui_words.h"
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef BB_RESIDENT_MODULE_BUILD
#include "bb_bios_io.h"
#include "resident_module.h"
#ifdef __arm__
#include "mod_libc.h"
#endif

extern const bb_resident_imports *mod_imports(void);

extern bool mod_bb_bios_classify_ps1(const uint8_t *head, size_t head_len, const uint8_t *tail,
                                     size_t tail_len, uint32_t crc, bb_bios_entry *out);
extern unsigned mod_bb_ps1_bios_image_size(const char *name, uint32_t size);
extern int mod_bb_ps1_bios_preference(const char *name);

static const bb_bios_io *bios_io;

void mod_bb_bios_bind(const bb_bios_io *io) { bios_io = io; }

#define bb_bios_refresh()      mod_bb_bios_refresh(NULL)
#define bb_bios_settings_begin mod_bb_bios_settings_begin
#define bb_bios_forget         mod_bb_bios_forget
#define bb_bios_recheck_file   mod_bb_bios_recheck_file
#define bb_bios_label          mod_bb_bios_label
#define bb_bios_next           mod_bb_bios_next
#define bb_bios_from_text      mod_bb_bios_from_text
#define bb_bios_to_text        mod_bb_bios_to_text
#define bb_bios_resolve_other  mod_bb_bios_resolve_other
#define bb_bios_resolve        mod_bb_bios_resolve
#define bb_bios_validate_gba   mod_bb_bios_validate_gba
#define bb_bios_prepare_launch mod_bb_bios_prepare_launch

void mod_bb_bios_forget(void);
const bb_bios_entry *mod_bb_bios_resolve(bb_bios_system system, int value, unsigned region);

#define bios_cio()     (mod_imports()->room2_cheat_io)
#define bios_malloc(n) mod_imports()->alloc(n)
#define bios_realloc(p, n) mod_imports()->realloc_fn((p), (n))
#define bios_free(p)   mod_imports()->dealloc(p)
#define bios_fopen(p, m) bios_cio()->fopen((p), (m))
#define bios_fread(b, s, n, f) bios_cio()->fread((b), (s), (n), (f))
#define bios_fwrite(b, s, n, f) bios_cio()->fwrite((b), (s), (n), (f))
#undef ferror
#define bios_fgetc(f)  bios_cio()->fgetc(f)
#define bios_ferror(f) bios_cio()->ferror(f)
#define bios_fclose(f) bios_cio()->fclose(f)
#define bios_mkdir(p, m) bios_cio()->mkdir((p), (m))
#define bios_strpbrk(s, a) bios_cio()->strpbrk((s), (a))
#define bios_snprintf(...) bios_cio()->snprintf(__VA_ARGS__)
#define bios_crc32(c, b, n) bios_cio()->crc32((c), (const unsigned char *)(b), (unsigned int)(n))
#define bios_safe_begin(p) bios_cio()->safe_begin(p)
#define bios_safe_finish(f, p, o) bios_cio()->safe_finish((f), (p), (o))
#define bios_errno()   (*(bios_cio()->error()))
#define bios_ps1_classify mod_bb_bios_classify_ps1
#define bios_ps1_image_size mod_bb_ps1_bios_image_size
#define bios_ps1_preference mod_bb_ps1_bios_preference
#define bios_gba_classify(h, hl, c, o) (bios_io->io_gba_classify((h), (hl), (c), (o)))
#define bios_gba_image_size(n, s) (bios_io->io_gba_image_size((n), (s)))
#define bios_scope_read(p, fn, d) (bios_io->scope_read_file((p), (fn), (d)))
#define bios_scan_ms() (bios_io->scan_ms())
#define folder BBP_BIOS_DIR
#define index_path BBP_BIOS_INDEX_FILE

#else
#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <zlib.h>
#ifdef __3DS__
#include <3ds.h>
BB_MENU_OBJECT;
#endif

#define bios_malloc malloc
#define bios_realloc realloc
#define bios_free free
#define bios_fopen fopen
#define bios_fread fread
#define bios_fwrite fwrite
#define bios_fgetc fgetc
#define bios_ferror ferror
#define bios_fclose fclose
#define bios_mkdir mkdir
#define bios_strpbrk strpbrk
#define bios_snprintf snprintf
#define bios_crc32(c, b, n) crc32((c), (const Bytef *)(b), (n))
#define bios_safe_begin safe_begin
#define bios_safe_finish safe_finish
#define bios_errno() errno
#define bios_ps1_classify bb_bios_classify_ps1
#define bios_ps1_image_size bb_ps1_bios_image_size
#define bios_ps1_preference bb_ps1_bios_preference
#define bios_gba_classify bb_bios_classify_gba
#define bios_gba_image_size bb_gba_bios_image_size
#define bios_scope_read bb_scope_read_file
#endif

typedef struct {
	bb_bios_entry e;
	uint32_t size, mtime;
	uint8_t kind;            /* 0: this size, but not a BIOS; else bb_bios_system + 1 */
	uint8_t rank;            /* Automatic's filename precedence */
	bool verified;           /* content hashed in this refresh */
} item;

typedef struct { item *items; unsigned count, capacity; } catalog;
static catalog cached;
static bool loaded;
static bool scanned, settings_fresh, refresh_needed, cache_complete;

#ifdef BB_RESIDENT_MODULE_BUILD
_Static_assert(sizeof(BBP_BIOS_DIR) + sizeof(((item *)0)->e.file) <= 320, "BIOS catalogue path capacity");
#elif defined(__3DS__)
#define folder BBP_BIOS_DIR
#define index_path BBP_BIOS_INDEX_FILE
_Static_assert(sizeof(BBP_BIOS_DIR) + sizeof(((item *)0)->e.file) <= 320, "BIOS catalogue path capacity");
#else
static const char *folder = BBP_BIOS_DIR, *index_path = BBP_BIOS_INDEX_FILE;
static unsigned card_reads;
void bb_bios_set_paths(const char *f, const char *i) { folder = f; index_path = i; }
unsigned bb_bios_card_reads(void) { return card_reads; }
const char *bb_bios_folder(void) { return folder; }
#endif

enum { SCAN_ENTRIES = 512, SCAN_MS = 750 };
static uint64_t scan_time(void)
{
#ifdef BB_RESIDENT_MODULE_BUILD
	return bios_scan_ms();
#elif defined(__3DS__)
	return svcGetSystemTick() / (SYSCLOCK_ARM11 / 1000);
#else
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return (uint64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
#endif
}

static bool wanted_name(const char *name)
{
	if (!name[0] || (name[0] == '.' && (!name[1] || (name[1] == '.' && !name[2])))) return false;
	return !bios_strpbrk(name, "/\\|\r\n") && strlen(name) < sizeof(((bb_bios_entry *)0)->file);
}

/* A file is named by its path under the BIOS folder: directly in it, or one level down in the folder of its system. */
static const char *const sub_dir[] = {BB_BIOS_PS1_DIR, BB_BIOS_GBA_DIR};   /* by bb_bios_system */
enum { SUB_LEN = 4 };
static int sub_of(const char *file)   /* the system of a file's folder, or -1 for the BIOS folder itself */
{
	for (unsigned s = 0; s < sizeof(sub_dir) / sizeof(*sub_dir); s++)
		if (!strncmp(file, sub_dir[s], SUB_LEN)) return (int)s;
	return -1;
}
static const char *base_of(const char *file) { return sub_of(file) < 0 ? file : file + SUB_LEN; }
/* What a system takes from this file by name and size, or 0: a folder holds only its own system's files. */
static unsigned image_size_for(unsigned system, const char *file, uint32_t size)
{
	const int sub = sub_of(file);
	if (sub >= 0 && (unsigned)sub != system) return 0;
	return system == BB_BIOS_PS1 ? bios_ps1_image_size(base_of(file), size) : bios_gba_image_size(file, size);
}

/* The one place a BIOS file is opened to be understood. */
static bool classify_file(const char *path, const char *name, unsigned system, unsigned image_size, item *it,
                          uint64_t deadline)
{
	if (scan_time() >= deadline) return false;
	FILE *f = bios_fopen(path, "rb");
	if (!f) return false;
#if !defined(__3DS__) && !defined(BB_RESIDENT_MODULE_BUILD)
	card_reads++;
#endif
	/* Both supported images are a whole number of blocks; the final block has the PS1 region and version. */
	uint8_t buf[4096], head[BB_BIOS_HEAD];
	unsigned long crc = 0;
	unsigned left = image_size;
	while (left && scan_time() < deadline && bios_fread(buf, sizeof(buf), 1, f) == 1) {
		if (left == image_size) memcpy(head, buf, sizeof(head));
		crc = bios_crc32(crc, buf, sizeof(buf));
		left -= sizeof(buf);
	}
	bool complete = !left && scan_time() < deadline && bios_fgetc(f) == EOF && !bios_ferror(f);
	if (bios_fclose(f) || !complete) return false;
	strcpy(it->e.file, name);
	bool recognized = system == BB_BIOS_PS1
		? bios_ps1_classify(head, sizeof(head), buf + sizeof(buf) - BB_BIOS_TAIL, BB_BIOS_TAIL,
		                    (uint32_t)crc, &it->e)
		: bios_gba_classify(head, sizeof(head), (uint32_t)crc, &it->e);
	it->kind = recognized && it->e.crc > BB_BIOS_BUILTIN ? system + 1 : 0;
	it->rank = it->kind == BB_BIOS_PS1 + 1 ? bios_ps1_preference(base_of(name)) : 100;
	return true;
}

static item *append_item(catalog *list)
{
	if (list->count == list->capacity) {
		unsigned cap = list->capacity ? list->capacity * 2 : 8;
		const size_t max_items = SIZE_MAX / sizeof(item);
		if (cap <= list->capacity || cap > max_items) return NULL;
		item *grown = bios_realloc(list->items, cap * sizeof(item));
		if (!grown) return NULL;
		list->items = grown;
		list->capacity = cap;
	}
	return &list->items[list->count++];
}

/* Disposable cache, separate from the checksum choices in game settings. Read the array in one I/O call. The magic
 * changes whenever what a row holds does (labels, paths), so an older cache is read again, never trusted. */
enum { INDEX_MAGIC = 0x35465742, INDEX_MAX = (64 * 1024 - 12) / sizeof(item) };
typedef struct { uint32_t magic, count, crc; } index_header;
_Static_assert(sizeof(item) == 128 && sizeof(index_header) == 12, "BIOS cache record size");

static bool read_index(FILE *f, void *data)
{
	catalog *list = data;
	index_header h;
	if (bios_fread(&h, sizeof(h), 1, f) != 1 || h.magic != INDEX_MAGIC || h.count > INDEX_MAX) return false;
	if (!h.count) return bios_fgetc(f) == EOF && h.crc == 0;
	item *items = bios_malloc(h.count * sizeof(*items));
	if (!items) return false;
	list->items = items;
	if (bios_fread(items, sizeof(*items), h.count, f) != h.count || bios_fgetc(f) != EOF ||
	    bios_crc32(0, items, h.count * sizeof(*items)) != h.crc)
		return false;
	for (unsigned i = 0; i < h.count; i++) {
		item *it = &items[i];
		it->verified = false;
		if (!memchr(it->e.file, 0, sizeof(it->e.file)) || !wanted_name(base_of(it->e.file)) ||
		    it->kind > BB_BIOS_SYSTEMS || (it->kind && sub_of(it->e.file) >= 0 && sub_of(it->e.file) != it->kind - 1) ||
		    (it->kind && (it->e.crc <= BB_BIOS_BUILTIN ||
		    it->e.region > (it->kind == BB_BIOS_PS1 + 1 ? BB_BIOS_REGION_EU : 0) || !memchr(it->e.name, 0, sizeof(it->e.name)))))
			*it = (item){0};   /* force a reread of this file */
	}
	list->count = list->capacity = h.count;
	return true;
}

static void write_index(void)
{
	if (cached.count > INDEX_MAX) return;
#if defined(__3DS__) || defined(BB_RESIDENT_MODULE_BUILD)
	bios_mkdir(BBP_CONFIG_DIR, 0777);
#endif
	FILE *f = bios_safe_begin(index_path);
	if (!f) return;
	index_header h = {INDEX_MAGIC, cached.count, (uint32_t)bios_crc32(0, cached.items, cached.count * sizeof(item))};
	bool ok = bios_fwrite(&h, sizeof(h), 1, f) == 1;
	if (ok && h.count) ok = bios_fwrite(cached.items, sizeof(item), h.count, f) == h.count;
	bios_safe_finish(f, index_path, ok);
}

static void load_index(void)
{
	if (loaded) return;
	if (bios_scope_read(index_path, read_index, &cached) != BB_SCOPE_READ) bb_bios_forget();
	else cache_complete = true;
	loaded = true;
}

void bb_bios_settings_begin(void)
{
	load_index();
	settings_fresh = false;
}

/* Prefer visible files at equal rank. The same firmware can have several
 * usable names, so replace entries by path and keep the other CRC matches. */
static void retain_partial_ps1(const catalog *listing)
{
	for (unsigned i = listing->count; i-- > 0;) {
		const item *it = &listing->items[i];
		unsigned pos = 0;
		while (pos < cached.count && strcmp(cached.items[pos].e.file, it->e.file)) pos++;
		if (it->kind != BB_BIOS_PS1 + 1) {
			if (it->verified && pos < cached.count && cached.items[pos].kind == BB_BIOS_PS1 + 1)
				cached.items[pos] = *it;
			continue;
		}
		if (pos == cached.count && (pos >= INDEX_MAX + SCAN_ENTRIES || !append_item(&cached))) continue;
		memmove(cached.items + 1, cached.items, pos * sizeof(*it));
		cached.items[0] = *it;
	}
}

static int bios_stat_file(const char *path, uint32_t *size_out, uint32_t *mtime_out)
{
#ifdef BB_RESIDENT_MODULE_BUILD
	return bios_io->stat_reg(path, size_out, mtime_out);
#else
	struct stat st;
	if (stat(path, &st)) return errno == ENOENT ? 0 : -1;
	if (!S_ISREG(st.st_mode) || (uint64_t)st.st_size > UINT32_MAX) return 0;
	*size_out = (uint32_t)st.st_size;
	*mtime_out = (uint32_t)st.st_mtime;
	return 1;
#endif
}

typedef struct {
	catalog listing;
	item *old;
	unsigned nold, visited;
	uint64_t deadline;
	bool changed, complete, stop;
	const int *cancel;
} scan_state;

/* One folder of the BIOS folder: sub is -1 for the folder itself, else a system's own folder. A folder that is not
 * there holds nothing. Anything that ends the walk early leaves complete false and stops the folders after it. */
static void scan_folder(int sub, scan_state *s)
{
	char path[320];
	const size_t prefix = strlen(folder);
	if (prefix >= sizeof(path) - 1 - SUB_LEN) { s->complete = false; s->stop = true; return; }
	memcpy(path, folder, prefix);
	path[prefix] = '/';
	char *rel = path + prefix + 1, *leaf = rel;
	if (sub >= 0) {
		memcpy(rel, sub_dir[sub], SUB_LEN);
		rel[SUB_LEN - 1] = '\0';   /* the folder's own name, to open it */
		leaf = rel + SUB_LEN;
	}
#ifdef BB_RESIDENT_MODULE_BUILD
	void *dir = bios_io->dir_open(sub >= 0 ? path : folder);
#else
	DIR *dir = opendir(sub >= 0 ? path : folder);
#endif
	if (sub >= 0) rel[SUB_LEN - 1] = '/';
	if (!dir) {
		const int err = bios_errno();
		if (err == ENOENT || (sub >= 0 && err == ENOTDIR)) return;
		s->complete = false;
		s->stop = sub < 0;
		return;
	}
	bool done = false;
	/* The background picker can read many images. Give each entry its own
	 * bounded slice without rewinding the directory. Launch has one slice
	 * for the entire walk. Both stop at the same directory entry limit. */
	for (; s->visited < SCAN_ENTRIES; s->visited++) {
		if (s->cancel) {
			if (__atomic_load_n(s->cancel, __ATOMIC_ACQUIRE)) break;
			s->deadline = scan_time() + SCAN_MS;
		}
		else if (scan_time() >= s->deadline) break;
		int derr = 0;
#ifdef BB_RESIDENT_MODULE_BUILD
		const char *ename = bios_io->dir_next(dir, &derr);
#else
		errno = 0;
		struct dirent *ent = readdir(dir);
		const char *ename = ent ? ent->d_name : NULL;
		derr = errno;
#endif
		if (s->cancel && __atomic_load_n(s->cancel, __ATOMIC_ACQUIRE)) break;
		if (!ename) {done = !derr; break;}
		if (!wanted_name(ename) || strlen(ename) >= sizeof(path) - (size_t)(leaf - path) ||
		    strlen(ename) + (size_t)(leaf - rel) >= sizeof(((bb_bios_entry *)0)->file)) continue;
		strcpy(leaf, ename);
		uint32_t size = 0, mtime = 0;
		int sr = bios_stat_file(path, &size, &mtime);
		if (sr < 0) break;
		if (sr == 0) continue;
		unsigned id = sub >= 0 ? (unsigned)sub : BB_BIOS_PS1;
		unsigned image_size = image_size_for(id, rel, size);
		if (!image_size && sub < 0) {
			id = BB_BIOS_GBA;
			image_size = image_size_for(id, rel, size);
		}
		if (!image_size) continue;
		item *it = append_item(&s->listing);
		if (!it) {
			bios_errno() = ENOMEM;
			break;
		}
		memset(it, 0, sizeof(*it));
		unsigned k = 0;
		while (k < s->nold && !(s->old[k].size == size && s->old[k].mtime == mtime && !strcmp(s->old[k].e.file, rel))) k++;
		if (k < s->nold) *it = s->old[k];
		else {
			it->size = size;
			it->mtime = mtime;
			if (!classify_file(path, rel, id, image_size, it, s->deadline)) {
				s->listing.count--;
				break;
			}
			it->verified = true;
			s->changed = true;
		}
	}
#ifdef BB_RESIDENT_MODULE_BUILD
	if (bios_io->dir_close(dir)) done = false;
#else
	if (closedir(dir)) done = false;
#endif
	if (!done) { s->complete = false; s->stop = true; }
}

#ifdef BB_RESIDENT_MODULE_BUILD
void mod_bb_bios_refresh(const int *cancel)
#else
static void refresh_catalog(const int *cancel)
#endif
{
	load_index();
	scanned = settings_fresh = true;
	refresh_needed = false;
	scan_state s = {.cancel = cancel, .old = cached.items, .nold = cached.count, .deadline = scan_time() + SCAN_MS, .complete = true};
	for (unsigned i = 0; i < s.nold; i++) s.old[i].verified = false;
	for (int sub = -1; sub < (int)(sizeof(sub_dir) / sizeof(*sub_dir)) && !s.stop; sub++) scan_folder(sub, &s);
	refresh_needed = !s.complete;
	/* A cancelled picker shows exactly this walk's prefix, even for GBA.
	 * Keep the disk index intact and force a fresh search at launch. */
	if (!cancel && !s.complete && (cache_complete || s.nold || !s.listing.count)) {
		retain_partial_ps1(&s.listing);
		bios_free(s.listing.items);
		return;
	}
	item *fresh = s.listing.items;
	const unsigned nfresh = s.listing.count;
	bool changed = s.changed || nfresh != s.nold;
	/* a stable sort: the core's name order first, the others as the folder lists them */
	for (unsigned i = 1; i < nfresh; i++) {
		item t = fresh[i];
		unsigned j = i;
		while (j > 0 && fresh[j - 1].rank > t.rank) { fresh[j] = fresh[j - 1]; j--; }
		fresh[j] = t;
	}
	for (unsigned i = 0; i < nfresh && !changed; i++)
		if (strcmp(fresh[i].e.file, s.old[i].e.file)) changed = true;
	bios_free(s.old);
	cached = s.listing;
	cache_complete = s.complete;
	if (changed && s.complete && scan_time() < s.deadline) write_index();
}

#ifndef BB_RESIDENT_MODULE_BUILD
void bb_bios_refresh(void) { refresh_catalog(NULL); }
#endif

void bb_bios_forget(void)
{
	bios_free(cached.items);
	cached = (catalog){0};
	loaded = scanned = settings_fresh = refresh_needed = cache_complete = false;
}
#if !defined(__3DS__) && !defined(BB_RESIDENT_MODULE_BUILD)
bool bb_bios_loaded(void) { return loaded; }
#endif

void bb_bios_recheck_file(uint32_t crc)
{
	/* A file replaced within the SD timestamp's granularity can still look current. */
	for (unsigned i = 0; i < cached.count; i++)
		if (cached.items[i].e.crc == crc) { cached.items[i].size = 0; refresh_needed = true; }
}

#if !defined(__3DS__) && !defined(BB_RESIDENT_MODULE_BUILD)
/* Two copies of the same BIOS are one choice, in Automatic's preferred order. */
static bool unique(unsigned i)
{
	for (unsigned j = 0; j < i; j++)
		if (cached.items[j].size && cached.items[j].kind == cached.items[i].kind &&
		    cached.items[j].e.crc == cached.items[i].e.crc) return false;
	return true;
}

unsigned bb_bios_count(bb_bios_system system)
{
	unsigned n = 0;
	for (unsigned i = 0; i < cached.count; i++) n += cached.items[i].size && cached.items[i].kind == system + 1 && unique(i);
	return n;
}

const bb_bios_entry *bb_bios_at(bb_bios_system system, unsigned index)
{
	for (unsigned i = 0; i < cached.count; i++)
		if (cached.items[i].size && cached.items[i].kind == system + 1 && unique(i) && index-- == 0) return &cached.items[i].e;
	return NULL;
}
#endif

const char *bb_bios_label(bb_bios_system system, int value)
{
	if (value == BB_BIOS_AUTOMATIC) return "Automatic";
	if (value == BB_BIOS_BUILTIN) return "Built-in";
	const bb_bios_entry *e = bb_bios_resolve(system, value, BB_BIOS_REGION_US);
	if (e && e->crc == (uint32_t)value) return e->name;
	return refresh_needed ? "Search incomplete" : "Missing file";
}

/* The menu owns the list and the order of stepping. Borrow entries only until the next refresh. */
const bb_bios_entry *bb_bios_next(bb_bios_system system, unsigned *cursor, bool *incomplete)
{
	if (!settings_fresh) bb_bios_refresh();
	*incomplete = refresh_needed;
	while (*cursor < cached.count) {
		const item *it = &cached.items[(*cursor)++];
		if (it->size && it->kind == system + 1) return &it->e;
	}
	return NULL;
}

bool bb_bios_from_text(const char *text, int *value)
{
	if (!text) return false;
	if (!strcmp(text, "auto")) { *value = BB_BIOS_AUTOMATIC; return true; }
	if (!strcmp(text, "HLE")) { *value = BB_BIOS_BUILTIN; return true; }
	uint32_t crc = 0;
	for (unsigned i = 0; i < 8; i++, text++) {
		unsigned digit = (unsigned)(*text - '0');
		if (digit > 9) digit = (unsigned)(*text - 'a') + 10;
		if (digit > 15 || (*text > '9' && *text < 'a')) return false;
		crc = crc << 4 | digit;
	}
	if (*text) return false;
	if (crc <= BB_BIOS_BUILTIN) return false;
	*value = (int)crc;
	return true;
}

const char *bb_bios_to_text(int value, char out[9])
{
	if (value == BB_BIOS_AUTOMATIC) return "auto";
	if (value == BB_BIOS_BUILTIN) return "HLE";
	uint32_t crc = (uint32_t)value;
	out[8] = '\0';
	for (unsigned i = 8; i > 0; crc >>= 4)
		out[--i] = "0123456789abcdef"[crc & 15];
	return out;
}

static item *resolve_item(bb_bios_system system, int value, unsigned region,
                          const bb_bios_entry *exclude)
{
	if (value == BB_BIOS_BUILTIN) return NULL;
	item *file = NULL;
	unsigned rank = UINT_MAX;
	for (unsigned i = 0; i < cached.count; i++) {
		item *it = &cached.items[i];
		if (!it->size || it->kind != system + 1 || &it->e == exclude) continue;
		unsigned priority = it->e.crc == (uint32_t)value ? 0 : it->e.region == region ? 1 : 2 + it->e.region;
		unsigned score = priority * 256 + it->rank;
		if (score < rank) { file = it; rank = score; }
	}
	return file;
}

const bb_bios_entry *bb_bios_resolve_other(bb_bios_system system, int value, unsigned region,
                                           const bb_bios_entry *exclude)
{
	const item *file = resolve_item(system, value, region, exclude);
	return file ? &file->e : NULL;
}

const bb_bios_entry *bb_bios_resolve(bb_bios_system system, int value, unsigned region)
{
	return bb_bios_resolve_other(system, value, region, NULL);
}

/* A known name can be checked without enumerating the folder. A zero size
 * keeps the name and CRC for subsequent retries but excludes it from resolution. */
static bool named_stat(const char *name, unsigned system, char path[320], uint32_t *size_out, uint32_t *mtime_out)
{
	int n = bios_snprintf(path, 320, "%s/%s", folder, name);
	if (n < 0 || n >= 320 || bios_stat_file(path, size_out, mtime_out) <= 0)
		return false;
	return image_size_for(system, name, *size_out);
}

void bb_bios_validate_gba(const char *name)
{
	item *it = cached.items;
	unsigned i = 0;
	if (!wanted_name(base_of(name)) || strlen(name) >= sizeof(((bb_bios_entry *)0)->file)) return;
	for (; i < cached.count && strcasecmp(it[i].e.file, name); i++) {}
	it = i < cached.count ? &it[i] : NULL;
	char path[320];
	uint32_t size = 0, mtime = 0;
	if (!named_stat(name, BB_BIOS_GBA, path, &size, &mtime)) {
		if (it) it->size = 0;
		return;
	}
	/* Settings reuses unchanged metadata. A same-size rewrite within the
	 * timestamp resolution can keep this label until launch hashes the file. */
	if (it && it->size == size && it->mtime == mtime) return;
	item verified = {.size = size, .mtime = mtime};
	if (classify_file(path, name, BB_BIOS_GBA, verified.size, &verified, scan_time() + SCAN_MS)) {
		if (!it) it = append_item(&cached);
		if (it) *it = verified;
	} else if (it) it->size = 0;
}

/* Try the exact cached choice even if its name lies outside the scan limit.
 * Hash it here when enumeration did not finish, before handing off to reset. */
static void revalidate_choice(unsigned system, uint32_t choice)
{
	const uint64_t deadline = scan_time() + SCAN_MS;
	for (unsigned i = 0; i < cached.count; i++) {
		item *it = &cached.items[i];
		if (it->kind != system + 1 || it->e.crc != choice || it->verified) continue;
		if (scan_time() >= deadline) break;
		it->size = 0;
		char path[320];
		uint32_t size = 0, mtime = 0;
		item verified = {0};
		if (named_stat(it->e.file, system, path, &size, &mtime) &&
		    classify_file(path, it->e.file, system, size, &verified, deadline) &&
		    verified.kind == it->kind && verified.e.crc == choice) {
			it->size = size;
			it->mtime = mtime;
		}
	}
}

/* Check the two paths reset would receive for each region. A missing path
 * does not invalidate other copies of that firmware. */
static void revalidate_automatic(void)
{
	const uint64_t deadline = scan_time() + SCAN_MS;
	unsigned checked = 0;
	for (unsigned region = 0; region <= BB_BIOS_REGION_EU; region++) {
		const bb_bios_entry *first = NULL;
		while (checked < SCAN_ENTRIES && scan_time() < deadline) {
			item *file = resolve_item(BB_BIOS_PS1, BB_BIOS_AUTOMATIC, region, first);
			if (!file) break;
			char path[320];
			uint32_t size = 0, mtime = 0;
			checked++;
			if (!named_stat(file->e.file, BB_BIOS_PS1, path, &size, &mtime)) file->size = 0;
			else if (first) break;
			else first = &file->e;
		}
	}
}

bool bb_bios_prepare_launch(bb_bios_system system, int value)
{
	load_index();
	const bb_bios_entry *file = bb_bios_resolve(system, value, BB_BIOS_REGION_US);
	const bool explicit = (uint32_t)value > BB_BIOS_BUILTIN;
	bool refresh = !scanned || refresh_needed || (explicit && (!file || file->crc != (uint32_t)value));
	if (!refresh && system == BB_BIOS_PS1) {
		for (unsigned region = 0; region <= BB_BIOS_REGION_EU; region++) {
			item *ranked = resolve_item(system, value, region, NULL);
			if (!ranked) continue;
			char path[320];
			uint32_t size = 0, mtime = 0;
			if (named_stat(ranked->e.file, system, path, &size, &mtime)) continue;
			ranked->size = 0;
			refresh = true;
			break;
		}
	}
	if (refresh) bb_bios_refresh();
	if (refresh_needed && explicit) revalidate_choice(system, (uint32_t)value);
	else if (refresh_needed && system == BB_BIOS_PS1 && value == BB_BIOS_AUTOMATIC)
		revalidate_automatic();
	return !refresh_needed;
}
