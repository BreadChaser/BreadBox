/* Resident SD storage and index for notebook drawings (part 04_doodle). GPL-2.0-or-later. */
#include "doodle.h"
#include "doodle_store_io.h"
#include "bb_paths.h"
#include "resident_module.h"
#include "safefile.h"
#include <errno.h>
#include <string.h>

#ifdef __arm__
#include "mod_libc.h"
#endif

extern const bb_resident_imports *mod_imports(void);

extern const char *mod_doodle_key_norm(const char *key, char out[DOODLE_KEY_MAX]);
extern void mod_doodle_seal(doodle_t *d);
extern void mod_doodle_init(doodle_t *d, const char *page);
extern void mod_doodle_pen_up(doodle_t *d);
extern bool mod_doodle_valid(const uint8_t *f, size_t size);

#define KEY_AT DOODLE_HEAD
#define MAGIC  "BBD1"

static const bb_doodle_store_io *ds_io;
static void *(*mem_alloc)(size_t);
static void (*mem_release)(void *);
static uint32_t *index_hash;
static int index_n = -1;

#define ds_cio()         (mod_imports()->room2_cheat_io)
#define ds_errno()       (*(ds_cio()->error()))
#define ds_mkdir(p, m)   ds_cio()->mkdir((p), (m))
#define ds_snprintf(...) ds_cio()->snprintf(__VA_ARGS__)

void mod_doodle_store_bind(const bb_doodle_store_io *io) { ds_io = io; }

void mod_doodle_set_memory(void *(*alloc)(size_t), void (*release)(void *))
{
 mem_alloc = alloc;
 mem_release = release;
}

void *mod_doodle_alloc(size_t size)
{
 return mem_alloc ? mem_alloc(size) : mod_imports()->alloc(size);
}

void mod_doodle_release_block(void *p)
{
 if (!p) return;
 if (mem_release) mem_release(p);
 else mod_imports()->dealloc(p);
}

static unsigned ds_get16(const uint8_t *p) { return p[0] | (unsigned)p[1] << 8; }

static uint32_t ds_key_hash(const char *key)
{
 uint32_t h = UINT32_C(2166136261);
 for (; *key; key++) h = (h ^ (uint8_t)*key) * UINT32_C(16777619);
 return h;
}

static const char *ds_key(const doodle_t *d, char out[DOODLE_KEY_MAX])
{
 memcpy(out, d->file + KEY_AT + 1, d->file[KEY_AT]);
 out[d->file[KEY_AT]] = 0;
 return out;
}

static bool ds_head_ok(const void *head) { return !memcmp(head, MAGIC, 4); }
static bool ds_deep_ok(const void *data, size_t size) { return mod_doodle_valid((const uint8_t *)data, size); }

static const safe_format_t ds_format = {
 .size = DOODLE_FILE_BYTES,
 .head = DOODLE_HEAD,
 .valid = ds_head_ok,
 .deep = ds_deep_ok,
};

static const char *ds_root(void)
{
 const char *r = ds_io && ds_io->root_dir ? ds_io->root_dir() : NULL;
 return (r && r[0]) ? r : NULL;
}

static void ds_path_of_hash(char *out, size_t size, const char *root, uint32_t h)
{
 ds_snprintf(out, size, BBP_DOODLE_FMT, root, (unsigned long)h);
}

void mod_doodle_index_free(void)
{
 mod_doodle_release_block(index_hash);
 index_hash = NULL;
 index_n = -1;
}

bool mod_doodle_path(char *out, size_t size, const char *page)
{
 const char *root = ds_root();
 if (!root) return false;
 char key[DOODLE_KEY_MAX];
 ds_path_of_hash(out, size, root, ds_key_hash(mod_doodle_key_norm(page, key)));
 return true;
}

static int ds_index_find(uint32_t h)
{
 for (int i = 0; i < index_n; i++)
  if (index_hash[i] == h) return i;
 return -1;
}

void mod_doodle_index_note(const char *page, bool present)
{
 if (index_n < 0) return;
 char key[DOODLE_KEY_MAX];
 const uint32_t h = ds_key_hash(mod_doodle_key_norm(page, key));
 const int at = ds_index_find(h);
 if (present && at < 0) {
  if (!index_hash && !(index_hash = mod_doodle_alloc(DOODLE_INDEX_MAX * sizeof(*index_hash)))) { index_n = -1; return; }
  if (index_n == DOODLE_INDEX_MAX) { mod_doodle_release_block(index_hash); index_hash = NULL; index_n = -1; return; }
  index_hash[index_n++] = h;
 } else if (!present && at >= 0) {
  index_hash[at] = index_hash[--index_n];
  if (!index_n) { mod_doodle_release_block(index_hash); index_hash = NULL; }
 }
}

bool mod_doodle_load(doodle_t *d, const char *page)
{
 char key[DOODLE_KEY_MAX];
 mod_doodle_key_norm(page, key);
 mod_doodle_init(d, key);
 d->blocked = true;
 char path[SAFE_PATH_CAP], have[DOODLE_KEY_MAX];
 if (!mod_doodle_path(path, sizeof(path), key)) return false;
 safe_info_t info;
 uint8_t *f = ds_io->safe_load(path, &ds_format, 0, &info);
 if (!f) { d->blocked = info.outcome != SAFE_ABSENT; return false; }
 bool ok = !info.rejected && !info.weak && mod_doodle_valid(f, DOODLE_FILE_BYTES);
 if (ok) {
  memcpy(d->file, f, DOODLE_FILE_BYTES);
  ok = !strcmp(ds_key(d, have), key);
  if (ok) {
   d->used = (uint16_t)ds_get16(f + 8);
   d->strokes = (uint16_t)ds_get16(f + 10);
  }
 }
 ds_io->safe_release(f);
 if (!ok) mod_doodle_init(d, key);
 d->loaded = ok;
 d->blocked = !ok;
 return ok;
}

bool mod_doodle_save(doodle_t *d)
{
 if (ds_io->family_blocked && ds_io->family_blocked(false)) return false;
 const char *root = ds_root();
 if (!root) return false;
 char path[SAFE_PATH_CAP], key[DOODLE_KEY_MAX];
 ds_key(d, key);
 if (!mod_doodle_path(path, sizeof(path), key)) return false;
 mod_doodle_pen_up(d);
 // A directory listing is a hint. Even a stale negative cannot authorize replacement.
 unsigned present;
 if (d->blocked || (!d->loaded && ds_io->candidates(path, &present) != SAFE_NAME_ABSENT)) return false;
 if (!d->loaded && !d->strokes) { d->changed = false; return true; }
 bool ok;
 if (d->strokes == 0) {
  ds_io->safe_remove(path);
  ok = ds_io->safe_name(path, NULL) == SAFE_NAME_ABSENT;
 } else {
  ds_mkdir(root, 0777);
  mod_doodle_seal(d);
  ok = ds_io->safe_write(path, &ds_format, d->file, false);
 }
 if (ok) {
  d->loaded = d->strokes != 0;
  d->changed = false;
  mod_doodle_index_note(key, d->strokes != 0);
 }
 return ok;
}

static bool ds_drawing_name(const char *name, uint32_t *h)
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

static bool ds_listed(const uint32_t *list, int n, uint32_t h)
{
 for (int i = 0; i < n; i++)
  if (list[i] == h) return true;
 return false;
}

void mod_doodle_index_scan(void)
{
 mod_doodle_index_free();
 const char *root = ds_root();
 if (!root) { index_n = 0; return; }
 void *dir = ds_io->dir_open(root);
 if (!dir) {
  if (ds_errno() == ENOENT) index_n = 0;
  return;
 }
 index_hash = mod_doodle_alloc(DOODLE_INDEX_MAX * sizeof(*index_hash));
 int n = 0;
 bool whole = index_hash != NULL;
 const char *ename;
 while (whole && (ds_errno() = 0, ename = ds_io->dir_next(dir)) != NULL) {
  uint32_t h;
  if (!ds_drawing_name(ename, &h) || ds_listed(index_hash, n, h)) continue;
  if (n == DOODLE_INDEX_MAX) { whole = false; break; }
  index_hash[n++] = h;
 }
 if (ds_errno()) whole = false;
 if (ds_io->dir_close(dir)) whole = false;
 if (whole) index_n = n;
 if (!whole || !n) { mod_doodle_release_block(index_hash); index_hash = NULL; }
}

bool mod_doodle_index_maybe(const char *page)
{
 char key[DOODLE_KEY_MAX];
 return index_n < 0 || ds_index_find(ds_key_hash(mod_doodle_key_norm(page, key))) >= 0;
}

int mod_doodle_index_count(void) { return index_n; }

int mod_doodle_clear_all(void)
{
 const char *root = ds_root();
 if (!root) return 0;
 int removed = 0;
 void *dir = ds_io->dir_open(root);
 if (dir) {
  char path[SAFE_PATH_CAP];
  uint32_t h;
  uint32_t *names = mod_doodle_alloc(DOODLE_INDEX_MAX * sizeof(*names));
  int n = 0;
  const char *ename;
  while (names && n < DOODLE_INDEX_MAX && (ename = ds_io->dir_next(dir)) != NULL)
   if (ds_drawing_name(ename, &h) && !ds_listed(names, n, h)) names[n++] = h;
  ds_io->dir_close(dir);
  for (int i = 0; i < n; i++) {
   ds_path_of_hash(path, sizeof(path), root, names[i]);
   ds_io->safe_remove(path);
   if (ds_io->safe_name(path, NULL) == SAFE_NAME_ABSENT) removed++;
  }
  mod_doodle_release_block(names);
 }
 mod_doodle_index_scan();
 return removed;
}
