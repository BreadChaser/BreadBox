/* Drawings on the notebook pages, the portable part: the stroke list, its file, drawing it into a layer, and the
 * folder of drawings on the SD card (doodle.h). Host test: tests/doodle. */
#include "doodle.h"
#include "bb_paths.h"
#include <dirent.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "safefile.h"
#include "ui_style.h"
#ifdef __3DS__
#include "cold_code.h"
#include "app_log.h"
BB_MENU_OBJECT_TEXT_CONST;
#define DOODLE_DEFAULT_ROOT BBP_DOODLES_DIR
#else
#define DOODLE_DEFAULT_ROOT "doodles"
#endif

#define KEY_AT DOODLE_HEAD               // the key's length, then the key
#define MAGIC "BBD1"
#define SMOOTH .5f                       // each sample moves the pencil half way to the stylus (a resistive screen jitters)
#define HEAP_KEEP (512u * 1024)          // doodle_memory_ok: largest free heap block left after the drawing's 8 KiB
#define LINEAR_KEEP (1024u * 1024)       // ... and linear memory after the layer's textures (80 KiB)
#define LINEAR_NEED (96u * 1024)       // the layer (80 KiB), the strokes (8 KiB), the listing (4 KiB), the state

static const float radius[DOODLE_TOOLS] = { 1.5f, .8f, 5.0f };   // soft pencil, sharp pencil, eraser (px)

uint32_t doodle_key_hash(const char *key)   /* FNV-1a */
{
	uint32_t h = UINT32_C(2166136261);
	for (; *key; key++) h = (h ^ (uint8_t)*key) * UINT32_C(16777619);
	return h;
}

float doodle_tool_radius(int tool) { return radius[tool >= 0 && tool < DOODLE_TOOLS ? tool : 0]; }

const char *doodle_key(const doodle_t *d, char out[DOODLE_KEY_MAX])
{
	memcpy(out, d->file + KEY_AT + 1, d->file[KEY_AT]);
	out[d->file[KEY_AT]] = 0;
	return out;
}

bool doodle_empty(const doodle_t *d) { return d->strokes == 0; }
bool doodle_head_ok(const void *head) { return !memcmp(head, MAGIC, 4); }
void doodle_editor_open(doodle_editor *e) { *e = (doodle_editor){ DOODLE_SOFT, false, false, false, false }; }
bool doodle_pencil_hit(int x, int y)
{
	return abs(x - (int)UI_DOODLE_PEN_CX) <= UI_DOODLE_PEN_HIT_X && abs(y - (int)UI_DOODLE_PEN_CY) <= UI_DOODLE_PEN_HIT_Y;
}
int doodle_tray_tab(int x)
{
	const int t = x * DOODLE_TABS / DOODLE_W;
	return t < 0 ? 0 : t >= DOODLE_TABS ? DOODLE_TABS - 1 : t;
}

bool doodle_memory_ok(uint32_t heap_largest, uint32_t linear_free)
{
	_Static_assert(LINEAR_KEEP + LINEAR_NEED == DOODLE_LINEAR_WANT, "doodle.h names the same need");
	return heap_largest >= HEAP_KEEP + sizeof(doodle_t) && linear_free >= LINEAR_KEEP + LINEAR_NEED;
}

// Probe in save order. An unreadable newer copy must not be mistaken for a damaged
// one just because an older copy verifies. Only quarantine after checking all names.
static void *drawing_read(const char *path, const safe_format_t *fmt, unsigned skip, safe_info_t *info)
{
	bool damaged = false;
	for (unsigned src = SAFE_CURRENT; src <= SAFE_TEMP; src++) {
		void *data = safe_load(path, fmt, skip | ~(1u << src), info);
		if (data && !info->weak) return data;
		if (info->failed) return NULL;
		if (data) safe_release(data);
		if (info->outcome != SAFE_ABSENT) damaged = true;
	}
	if (damaged) {
		info->outcome = SAFE_DAMAGED;
		if (bbp_family_blocked(false) || !safe_set_aside(path)) return NULL;
#ifdef __3DS__
		log_printf("doodle: set aside %s\n", path);
#endif
		info->outcome = SAFE_ABSENT;
	}
	return NULL;
}

#ifdef BB_USE_RESIDENT_MODULE
#include "doodle_store_io.h"
#include "resident_module.h"

static const bb_doodle_api *dm_mod;
static const bb_doodle_store_api *ds_mod;

#if defined(__3DS__) && !defined(BB_UI_FIXTURES)
#if BB_PROGRESS_PATHS
static const char *ds_io_root(void) { return bbp_drawings_dir(); }
#else
static const char *ds_io_root(void) { return DOODLE_DEFAULT_ROOT; }
#endif
void doodle_store_root(const char *dir) { (void)dir; }
bool doodle_store_ready(void) { return true; }
#else
static char *ds_root_ptr;
static const char *ds_io_root(void) { return ds_root_ptr; }
bool doodle_store_ready(void) { return ds_root_ptr && ds_root_ptr[0]; }
void doodle_store_root(const char *dir)
{
	free(ds_root_ptr);
	ds_root_ptr = dir && *dir ? strdup(dir) : NULL;
	if (ds_mod) ds_mod->index_free();
}
#endif

static bool ds_io_family_blocked(bool write_probe) { return bbp_family_blocked(write_probe); }
static void *ds_io_dir_open(const char *path) { return opendir(path); }
static const char *ds_io_dir_next(void *dp)
{
	struct dirent *e = readdir((DIR *)dp);
	return e ? e->d_name : NULL;
}
static int ds_io_dir_close(void *dp) { return closedir((DIR *)dp); }

static const bb_doodle_store_io ds_io = {
	.root_dir = ds_io_root,
	.family_blocked = ds_io_family_blocked,
	.dir_open = ds_io_dir_open,
	.dir_next = ds_io_dir_next,
	.dir_close = ds_io_dir_close,
	.safe_load = drawing_read,
	.safe_write = safe_write,
	.safe_remove = safe_remove,
	.safe_name = safe_name,
	.safe_release = safe_release,
	.candidates = safe_candidates,
};

void bb_doodle_store_bind(void)
{
	const bb_resident_exports *exp = bb_resident_exports_get();
	dm_mod = exp->doodle;
	ds_mod = exp->doodle_store;
	ds_mod->bind(&ds_io);
}

void doodle_set_memory(void *(*alloc)(size_t), void (*release)(void *)) { ds_mod->set_memory(alloc, release); }
void *doodle_alloc(size_t size) { return ds_mod->alloc(size); }
void doodle_release_block(void *p) { ds_mod->release_block(p); }
const char *doodle_key_norm(const char *key, char out[DOODLE_KEY_MAX]) { return dm_mod->key_norm(key, out); }
void doodle_init(doodle_t *d, const char *page) { dm_mod->init(d, page); }
bool doodle_pen(doodle_t *d, int tool, float x, float y, bool first, doodle_seg *seg) { return dm_mod->pen(d, tool, x, y, first, seg); }
void doodle_pen_up(doodle_t *d) { dm_mod->pen_up(d); }
bool doodle_undo(doodle_t *d) { return dm_mod->undo(d); }
void doodle_clear(doodle_t *d) { dm_mod->clear(d); }
bool doodle_valid(const uint8_t *f, size_t size) { return dm_mod->valid(f, size); }
int doodle_editor_step(doodle_editor *e, const doodle_keys *k, uint32_t down, uint32_t held, int x, int y, bool *first) { return dm_mod->editor_step(e, k, down, held, x, y, first); }
void doodle_stamp(doodle_raster *r, const doodle_seg *s) { dm_mod->stamp(r, s); }
void doodle_render(doodle_raster *r, const doodle_t *d) { dm_mod->render(r, d); }
void doodle_index_free(void) { ds_mod->index_free(); }
bool doodle_path(char *out, size_t size, const char *page) { return ds_mod->path(out, size, page); }
bool doodle_load(doodle_t *d, const char *page) { return ds_mod->load(d, page); }
bool doodle_save(doodle_t *d) { return ds_mod->save(d); }
void doodle_index_scan(void) { ds_mod->index_scan(); }
bool doodle_index_maybe(const char *page) { return ds_mod->index_maybe(page); }
int doodle_index_count(void) { return ds_mod->index_count(); }
void doodle_index_note(const char *page, bool present) { ds_mod->index_note(page, present); }
int doodle_clear_all(void) { return ds_mod->clear_all(); }

#else
// Every block the drawings hold comes from here (the app: linear memory, never the game's heap; host tests: a model).
static void *(*mem_alloc)(size_t);   // NULL: malloc / free (zeroed state, no initialised data)
static void (*mem_release)(void *);
void doodle_set_memory(void *(*alloc)(size_t), void (*release)(void *)) { mem_alloc = alloc; mem_release = release; }
void *doodle_alloc(size_t size) { return mem_alloc ? mem_alloc(size) : malloc(size); }
void doodle_release_block(void *p)
{
	if (!p) return;
	if (mem_release) mem_release(p);
	else free(p);
}

static unsigned get16(const uint8_t *p) { return p[0] | (unsigned)p[1] << 8; }

#include "../../modules/resident/doodle_engine.c"
static void seal(doodle_t *d) { doodle_seal(d); }

// ---------------------------------------------------------------- the SD card
static char root_text[192] = DOODLE_DEFAULT_ROOT;
static char *root = root_text;
bool doodle_store_ready(void) { return root && root[0]; }

static uint32_t *index_hash;
static int index_n = -1;   // -1: not listed (or the listing failed)

void doodle_store_root(const char *dir)
{
	snprintf(root_text, sizeof(root_text), "%s", dir);
	doodle_index_free();
}

void doodle_index_free(void)
{
	doodle_release_block(index_hash);
	index_hash = NULL;
	index_n = -1;
}

static void path_of_hash(char *out, size_t size, uint32_t h) { snprintf(out, size, BBP_DOODLE_FMT, root, (unsigned long)h); }
bool doodle_path(char *out, size_t size, const char *page)
{
	if (!doodle_store_ready()) return false;
	char key[DOODLE_KEY_MAX];
	path_of_hash(out, size, doodle_key_hash(doodle_key_norm(page, key)));
	return true;
}

static bool deep_ok(const void *data, size_t size) { return doodle_valid(data, size); }
static const safe_format_t format = {
	.size = DOODLE_FILE_BYTES,
	.head = DOODLE_HEAD,
	.valid = doodle_head_ok,
	.deep = deep_ok,
};

bool doodle_load(doodle_t *d, const char *page)
{
	char key[DOODLE_KEY_MAX];
	doodle_key_norm(page, key);
	doodle_init(d, key);
	d->blocked = true;
	char path[SAFE_PATH_CAP], have[DOODLE_KEY_MAX];
	if (!doodle_path(path, sizeof(path), key)) return false;
	safe_info_t info;
	uint8_t *f = drawing_read(path, &format, 0, &info);
	if (!f) { d->blocked = info.outcome != SAFE_ABSENT; return false; }
	bool ok = !info.rejected && !info.weak && doodle_valid(f, DOODLE_FILE_BYTES);
	if (ok) {
		doodle_t *probe = d;   // the file's key must be this page's (two names can share a hash)
		memcpy(probe->file, f, DOODLE_FILE_BYTES);
		ok = !strcmp(doodle_key(probe, have), key);
		if (ok) {
			d->used = (uint16_t)get16(f + 8);
			d->strokes = (uint16_t)get16(f + 10);
		}
	}
	safe_release(f);
	if (!ok) doodle_init(d, key);
	d->loaded = ok;
	d->blocked = !ok;
	return ok;
}

bool doodle_save(doodle_t *d)
{
	if (bbp_family_blocked(false)) return false;
	char path[SAFE_PATH_CAP], key[DOODLE_KEY_MAX];
	doodle_key(d, key);
	if (!doodle_path(path, sizeof(path), key)) return false;
	doodle_pen_up(d);
	// A directory listing is a hint. Even a stale negative cannot authorize replacement.
	unsigned present;
	if (d->blocked || (!d->loaded && safe_candidates(path, &present) != SAFE_NAME_ABSENT)) return false;
	if (!d->loaded && !d->strokes) { d->changed = false; return true; }
	bool ok;
	if (doodle_empty(d)) {
		safe_remove(path);
		ok = safe_name(path, NULL) == SAFE_NAME_ABSENT;
	} else {
		mkdir(root, 0777);
		seal(d);
		ok = safe_write(path, &format, d->file, false);
	}
	if (ok) {
		d->loaded = d->strokes != 0;
		d->changed = false;
		doodle_index_note(key, !doodle_empty(d));
	}
	return ok;
}

// A page's drawing on the card: <8 hex>.bbd, or the crash-safe code's copies of it (.bbd.bak, .bbd.tmp: what a power
// cut during a save leaves; the next load recovers from them, so they count as the page's drawing).
static bool drawing_name(const char *name, uint32_t *h)
{
	uint32_t v = 0;
	for (int i = 0; i < 8; i++) {
		const char c = name[i];
		const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
		if (d < 0) return false;
		v = v << 4 | (uint32_t)d;
	}
	if (strcmp(name + 8, ".bbd") && strcmp(name + 8, ".bbd.bak") && strcmp(name + 8, ".bbd.tmp")) return false;
	*h = v;
	return true;
}

static bool listed(const uint32_t *list, int n, uint32_t h)
{
	for (int i = 0; i < n; i++)
		if (list[i] == h) return true;
	return false;
}

void doodle_index_scan(void)
{
	doodle_index_free();
	if (!doodle_store_ready()) { index_n = 0; return; }
	DIR *dir = opendir(root);
	if (!dir) {
		if (errno == ENOENT) index_n = 0;   // no folder: no drawings
		return;
	}
	index_hash = doodle_alloc(DOODLE_INDEX_MAX * sizeof(*index_hash));
	int n = 0;
	bool whole = index_hash != NULL;
	for (struct dirent *e; whole && (errno = 0, e = readdir(dir)); ) {
		uint32_t h;
		if (!drawing_name(e->d_name, &h) || listed(index_hash, n, h)) continue;
		if (n == DOODLE_INDEX_MAX) { whole = false; break; }
		index_hash[n++] = h;
	}
	if (errno) whole = false;
	if (closedir(dir)) whole = false;
	if (whole) index_n = n;
	if (!whole || !n) { doodle_release_block(index_hash); index_hash = NULL; }   // an empty listing keeps no memory
}

static int index_find(uint32_t h)
{
	for (int i = 0; i < index_n; i++)
		if (index_hash[i] == h) return i;
	return -1;
}

bool doodle_index_maybe(const char *page)
{
	char key[DOODLE_KEY_MAX];
	return index_n < 0 || index_find(doodle_key_hash(doodle_key_norm(page, key))) >= 0;
}
int doodle_index_count(void) { return index_n; }

void doodle_index_note(const char *page, bool present)
{
	if (index_n < 0) return;
	char key[DOODLE_KEY_MAX];
	const uint32_t h = doodle_key_hash(doodle_key_norm(page, key));
	const int at = index_find(h);
	if (present && at < 0) {
		if (!index_hash && !(index_hash = doodle_alloc(DOODLE_INDEX_MAX * sizeof(*index_hash)))) { index_n = -1; return; }
		if (index_n == DOODLE_INDEX_MAX) { doodle_release_block(index_hash); index_hash = NULL; index_n = -1; return; }
		index_hash[index_n++] = h;
	} else if (!present && at >= 0) {
		index_hash[at] = index_hash[--index_n];
		if (!index_n) { doodle_release_block(index_hash); index_hash = NULL; }   // nothing listed: no memory held
	}
}

int doodle_clear_all(void)
{
	if (!doodle_store_ready()) return 0;
	int removed = 0;
	DIR *dir = opendir(root);
	if (dir) {
		char path[SAFE_PATH_CAP];
		uint32_t h;
		// names first, then the removals: a folder is not changed while it is being listed
		uint32_t *names = doodle_alloc(DOODLE_INDEX_MAX * sizeof(*names));
		int n = 0;
		for (struct dirent *e; names && n < DOODLE_INDEX_MAX && (e = readdir(dir)); )
			if (drawing_name(e->d_name, &h) && !listed(names, n, h)) names[n++] = h;
		closedir(dir);
		for (int i = 0; i < n; i++) {
			path_of_hash(path, sizeof(path), names[i]);
			safe_remove(path);
			if (safe_name(path, NULL) == SAFE_NAME_ABSENT) removed++;
		}
		doodle_release_block(names);
	}
	doodle_index_scan();
	return removed;
}
#endif
