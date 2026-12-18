#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "bb_paths.h"
#include "cold_code.h"
#include "covers_match.h"
#include "safefile.h"

#ifdef BB_RESIDENT_MODULE_BUILD
#include "resident_module.h"
#include "shelf_color_cache_io.h"
#ifdef __arm__
#include "mod_libc.h"
#endif

extern const bb_resident_imports *mod_imports(void);
static const bb_shelf_color_cache_io *scc_io;

void mod_shelf_color_cache_bind(const bb_shelf_color_cache_io *io) { scc_io = io; }

#define SHELF_CACHE_MAX 1024
typedef bb_shelf_box_color scc_box_color;
#define scc_cio()            (mod_imports()->room2_cheat_io)
#define scc_malloc(n)        mod_imports()->alloc(n)
#define scc_free(p)          mod_imports()->dealloc(p)
#define scc_linear_alloc(n)  (scc_io->linear_alloc(n))
#define scc_linear_free(p)   (scc_io->linear_free(p))
#define scc_sys_count()      (scc_io->system_count())
#define scc_sys_at(i)        (scc_io->system_at(i))
#define scc_sys_id(s)        (scc_io->system_id(s))
#define scc_idx_cancelled()  (scc_io->index_cancelled())
#define scc_idx_defer(f, a)  (scc_io->index_defer_low((f), (a)))
#define scc_errno()          (*(scc_cio()->error()))
#define scc_safe_text_open(p, m) scc_cio()->safe_text_open((p), (m))
#define scc_safe_recover(p)  scc_cio()->safe_recover(p)
#define scc_safe_begin(p)    scc_cio()->safe_begin(p)
#define scc_safe_finish(f, p, o) scc_cio()->safe_finish((f), (p), (o))
#define scc_fread(b, s, n, f) scc_cio()->fread((b), (s), (n), (f))
#define scc_fwrite(b, s, n, f) scc_cio()->fwrite((b), (s), (n), (f))
#undef ferror
#define scc_fgetc(f)         scc_cio()->fgetc(f)
#define scc_ferror(f)        scc_cio()->ferror(f)
#define scc_fclose(f)        scc_cio()->fclose(f)
#define scc_mkdir(p, m)      scc_cio()->mkdir((p), (m))
#define scc_qsort(b, n, s, c) scc_cio()->qsort((b), (n), (s), (c))
#define SCC_BSS
#else
#include "bb_index.h"
#include "bb_registry.h"
#include "shelf_color_cache.h"
#ifdef __3DS__
#include <3ds.h>
BB_MENU_OBJECT;
BB_MENU_TEXT_STRINGS;
#define scc_linear_alloc linearAlloc
#define scc_linear_free  linearFree
#else
#define scc_linear_alloc malloc
#define scc_linear_free  free
#endif
typedef box_color scc_box_color;
#define scc_malloc           malloc
#define scc_free             free
#define scc_sys_count()      bb_system_count
#define scc_sys_at(i)        bb_systems[i]
#define scc_sys_id(s)        ((s)->id)
#define scc_idx_cancelled()  bb_index_cancelled()
#define scc_idx_defer(f, a)  bb_index_defer_low((f), (a))
#define scc_errno()          errno
#define scc_safe_text_open   safe_text_open
#define scc_safe_recover     safe_recover
#define scc_safe_begin       safe_begin
#define scc_safe_finish      safe_finish
#define scc_fread            fread
#define scc_fwrite           fwrite
#define scc_fgetc            fgetc
#define scc_ferror           ferror
#define scc_fclose           fclose
#define scc_mkdir            mkdir
#define scc_qsort            qsort
#define SCC_BSS              BB_LATE_BSS
#endif

#define CACHE_DIR BBP_SHELF_DIR
#define CACHE_FILE BBP_SHELF_BOXES_FILE
#define CACHE_MAGIC 0x31434242u  /* BBC1 */
enum { NO_COVER = 1, HAS_LOGO = 2 };
/* Both 3DS builds use little endian. Reserved bytes make the file layout explicit. */
typedef struct {
 uint64_t key;
 uint32_t color, accent;
 uint8_t system, flags, reserved[6];
} color_record;
typedef struct {
 uint32_t magic, count;
 uint64_t registry;
 color_record records[];
} color_cache;
_Static_assert(sizeof(color_cache) == 16 && sizeof(color_record) == 24, "shelf cache layout");
/* Worker metadata is outside the portable file, which starts just after this header. */
typedef struct { _Alignas(color_cache) bool settled; } cache_job;

static size_t file_size(unsigned count)
{
 return sizeof(color_cache) + count * sizeof(color_record);
}

static uint64_t system_signature(void)
{
 uint64_t h = 14695981039346656037ULL;
 unsigned nsys = scc_sys_count();
 for (unsigned i = 0; i < nsys; i++)
  h = (h ^ covers_name_hash(scc_sys_id(scc_sys_at(i)))) * 1099511628211ULL;
 return h;
}

static int record_order(const void *a, const void *b)
{
 const color_record *x = a, *y = b;
 if (x->system != y->system) return (int)x->system - (int)y->system;
 return x->key < y->key ? -1 : x->key != y->key;
}

static color_cache *read_cache(bool *can_replace)
{
 *can_replace = false;
 FILE *f = scc_safe_text_open(CACHE_FILE, file_size(SHELF_CACHE_MAX));
 if (!f) {
  *can_replace = scc_errno() == ENOENT || scc_errno() == EFBIG;
  return NULL;
 }
 color_cache h;
 color_cache *data = NULL;
 bool header = scc_fread(&h, sizeof(h), 1, f) == 1 && h.magic == CACHE_MAGIC &&
     h.registry == system_signature() && h.count <= SHELF_CACHE_MAX;
 if (header) {
  data = scc_malloc(file_size(h.count));
  if (!data) { scc_fclose(f); return NULL; }
  *data = h;
  bool ok = scc_fread(data->records, sizeof(color_record), h.count, f) == h.count && scc_fgetc(f) == EOF;
  unsigned nsys = scc_sys_count();
  static const uint8_t zeros[6] = {0};
  for (unsigned i = 0; ok && i < h.count; i++) {
   const color_record *r = &data->records[i];
   ok = r->system < nsys && !(r->flags & ~(NO_COVER | HAS_LOGO)) &&
        (r->color ? !(r->flags & NO_COVER) : r->flags != 0) &&
        !memcmp(r->reserved, zeros, sizeof(r->reserved)) &&
        (!i || record_order(r-1, r) < 0);
  }
  if (!ok || scc_ferror(f)) { scc_free(data); data = NULL; }
 }
 *can_replace = !scc_ferror(f);
 scc_fclose(f);
 return data;
}

#ifdef BB_RESIDENT_MODULE_BUILD
bb_shelf_box_color *mod_shelf_color_cache_read(int *count)
#else
box_color *shelf_color_cache_read(int *count)
#endif
{
 *count = 0;
 bool can_replace;
 scc_safe_recover(CACHE_FILE);
 color_cache *data = read_cache(&can_replace);
 if (!data) return NULL;
 scc_box_color *out = data->count ? scc_malloc(data->count * sizeof(*out)) : NULL;
 if (out) {
  *count = (int)data->count;
  for (int i = 0; i < *count; i++) {
   const color_record *r = &data->records[i];
   out[i] = (scc_box_color){scc_sys_at(r->system), r->key, r->color, r->accent,
                            (r->flags & NO_COVER) != 0, (r->flags & HAS_LOGO) != 0, false};
  }
 }
 scc_free(data);
 return out;
}

/* Both lists are sorted. Keep the card's file if a known box vanished from
 * the new copy, or if a known colour or logo became unknown. */
static bool loses_art(const color_cache *old, const color_cache *next)
{
 unsigned at = 0;
 for (unsigned i = 0; i < old->count; i++) {
  const color_record *before = &old->records[i];
  while (at < next->count && record_order(&next->records[at], before) < 0) at++;
  if (at == next->count || record_order(&next->records[at], before)) return true;
  const color_record *after = &next->records[at];
  if ((before->color && !after->color) ||
      ((before->flags & HAS_LOGO) && !(after->flags & HAS_LOGO)) ||
      ((before->flags & NO_COVER) && !after->color && !(after->flags & NO_COVER))) return true;
 }
 return false;
}

static void cache_write(void *snapshot)
{
 cache_job *job = snapshot;
 if (scc_idx_cancelled()) { scc_free(job); return; }
 color_cache *next = (color_cache *)(job + 1);
 scc_qsort(next->records, next->count, sizeof(color_record), record_order);
 bool can_replace;
 scc_safe_recover(CACHE_FILE);
 color_cache *old = read_cache(&can_replace);
 size_t bytes = file_size(next->count);
 bool changed = old ? old->count != next->count || memcmp(old, next, bytes) : next->count != 0;
 bool accept = can_replace && (job->settled || !old || !loses_art(old, next));
 scc_free(old);
 if (accept && changed && !scc_idx_cancelled()) {
  (void)scc_mkdir(CACHE_DIR, 0777);
  FILE *f = scc_safe_begin(CACHE_FILE);
  if (f) {
   bool ok = scc_fwrite(next, 1, bytes, f) == bytes;
   scc_safe_finish(f, CACHE_FILE, ok && !scc_idx_cancelled());
  }
 }
 scc_free(job);
}

#ifdef BB_RESIDENT_MODULE_BUILD
bool mod_shelf_color_cache_queue(const bb_shelf_box_color *colors, int count, bool settled)
#else
bool shelf_color_cache_queue(const box_color *colors, int count, bool settled)
#endif
{
 if (count < 0 || count > SHELF_CACHE_MAX || (!count && !settled)) return false;
 cache_job *job = scc_malloc(sizeof(*job) + file_size((unsigned)count));
 if (!job) return false;
 job->settled = settled;
 color_cache *next = (color_cache *)(job + 1);
 *next = (color_cache){ .magic = CACHE_MAGIC, .registry = system_signature() };
 unsigned nsys = scc_sys_count();
 for (int i = 0; i < count; i++) {
  const scc_box_color *c = &colors[i];
  unsigned system = 0;
  while (system < nsys && scc_sys_at(system) != c->system) system++;
  if (system == nsys) continue;
  next->records[next->count++] = (color_record){ .key = c->key, .color = c->color, .accent = c->accent,
   .system = system, .flags = (c->nocover ? NO_COVER : 0) | (c->logo ? HAS_LOGO : 0) };
 }
 if ((next->count || settled) && scc_idx_defer(cache_write, job)) return true;
 scc_free(job);
 return false;
}

static scc_box_color *kept_heap SCC_BSS, *kept_linear SCC_BSS;
static int kept_count SCC_BSS;
static bool kept_valid SCC_BSS;

#ifdef BB_RESIDENT_MODULE_BUILD
bool mod_shelf_box_color_entry(const bb_shelf_box_info *b, bb_shelf_box_color *out)
{
 if (!(b->color || b->nocover || b->logo) || !b->key || !b->key[0]) return false;
 *out = (bb_shelf_box_color){b->system, covers_name_hash(b->key), b->color, b->accent,
                             b->nocover && !b->color, b->logo, false};
 return true;
}

bool mod_shelf_color_cache_capture(const void *boxes, int n)
{
 scc_free(kept_heap);
 if (kept_linear) scc_linear_free(kept_linear);
 kept_heap = kept_linear = NULL;
 kept_count = 0;
 kept_valid = n > 0;
 bb_shelf_box_info info;
 bb_shelf_box_color record;
 int known = 0;
 for (int i = 0; i < n; i++) {
  scc_io->box_info(boxes, i, &info);
  known += info.key && info.key[0] && (info.color || info.nocover || info.logo);
 }
 if (!known) return kept_valid;
 kept_heap = scc_malloc((size_t)known * sizeof(*kept_heap));
 if (!kept_heap) { kept_valid = false; return false; }
 for (int i = 0; i < n; i++) {
  scc_io->box_info(boxes, i, &info);
  if (mod_shelf_box_color_entry(&info, &record)) kept_heap[kept_count++] = record;
 }
 return true;
}

void mod_shelf_kept_colors_seat(void)
#else
bool shelf_box_color_entry(const bb_library_game *b, box_color *out)
{
 if(!(b->color || b->nocover || b->logo) || !b->key[0])return false;
 *out=(box_color){b->system,covers_name_hash(b->key),b->color,b->accent,b->nocover && !b->color,b->logo,false};
 return true;
}

bool shelf_color_cache_capture(const bb_library_game *boxes, int n)
{
 scc_free(kept_heap);
 if (kept_linear) scc_linear_free(kept_linear);
 kept_heap = kept_linear = NULL;
 kept_count = 0;
 kept_valid = n > 0;
 box_color record;
 int known = 0;
 for (int i = 0; i < n; i++) known += boxes[i].key[0] && (boxes[i].color || boxes[i].nocover || boxes[i].logo);
 if (!known) return kept_valid;
 kept_heap = scc_malloc(known * sizeof(*kept_heap));
 if (!kept_heap) { kept_valid = false; return false; }
 for (int i = 0; i < n; i++)
  if (shelf_box_color_entry(&boxes[i], &record)) kept_heap[kept_count++] = record;
 return true;
}

void shelf_kept_colors_seat(void)
#endif
{
 if (!kept_heap) return;
 size_t bytes = kept_count * sizeof(*kept_heap);
 kept_linear = scc_linear_alloc(bytes);
 if (kept_linear) memcpy(kept_linear, kept_heap, bytes);
 else kept_valid = false;
 scc_free(kept_heap);
 kept_heap = NULL;
}

#ifdef BB_RESIDENT_MODULE_BUILD
bool mod_shelf_color_cache_take(bb_shelf_box_color **out, int *count)
#else
bool shelf_color_cache_take(box_color **out, int *count)
#endif
{
 *out = NULL;
 *count = 0;
 if (!kept_valid) return false;
 kept_valid = false;
 if (!kept_count) return true;
 if (!kept_linear) return false;
 size_t bytes = kept_count * sizeof(*kept_linear);
 *out = scc_malloc(bytes);
 if (*out) { memcpy(*out, kept_linear, bytes); *count = kept_count; }
 scc_linear_free(kept_linear);
 kept_linear = NULL;
 return *out != NULL;
}
