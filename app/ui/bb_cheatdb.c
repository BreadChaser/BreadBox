/* Reader for the bundled cheat lists (include/breadbox/bb_cheatdb.h). Cold menu code: never in a frame. */
#include "bb_cheatdb.h"
#include "cold_code.h"
BB_MENU_OBJECT;   /* all menu code: its strings and tables go to the linker gaps */
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define HEADER_BYTES 32u
#define CACHE_SLOTS 3
#define RING_ROWS 16
#define SOURCES_MAX 255

typedef struct { uint32_t offset, packed, text, crc, first; } block_t;
typedef struct { uint32_t entries, nblocks; block_t *blocks; } cdb_game;
typedef struct { char *text; unsigned src, block, stamp; } slot_t;
typedef struct { unsigned index; char type; char desc[BB_CHEATDB_ROW_TEXT]; } row_t;
struct bb_cheatlist {
 bb_cheatdb db;
 unsigned nsrc, clock;
 cdb_game *src;
 uint32_t total;   /* the rows */
 uint32_t *map;    /* row -> (source << 24 | entry in the source); NULL: row i is entry i of the one source */
 slot_t cache[CACHE_SLOTS];
 row_t *ring;
};

static uint32_t cdb_le32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

uint64_t bb_cheat_hash(const char *code)
{
 uint64_t h = 14695981039346656037ull;
 for (; *code; code++)
  if (*code != ' ') h = (h ^ (uint8_t)toupper((uint8_t)*code)) * 1099511628211ull;
 return h;
}

/* The header's fields, checked against each other (not yet against the file's size). */
static __attribute__((noinline)) bool cdb_header_ok(const uint8_t *h, bb_cheatdb *db)
{
 if (memcmp(h, "BBCH", 4) || cdb_le32(h + 4) != 3 || (uint32_t)crc32(0, h, 28) != cdb_le32(h + 28)) return false;
 uint32_t key = cdb_le32(h + 8), count = cdb_le32(h + 12), index = cdb_le32(h + 16), data = cdb_le32(h + 20), size = cdb_le32(h + 24);
 if (key < 4 || key > BB_CHEATDB_MAX_KEY || key % 4 || count > 1u << 20 || index != HEADER_BYTES) return false;
 if ((uint64_t)index + (uint64_t)count * (key + 8) != data || data > size) return false;
 db->key_len = key; db->count = count; db->index_offset = index; db->data_offset = data; db->file_size = size;
 return true;
}

BB_MENU_CODE bool bb_cheatdb_open(bb_cheatdb *db, const char *path)
{
 memset(db, 0, sizeof(*db));
 FILE *f = fopen(path, "rb");
 if (!f) return false;
 uint8_t h[HEADER_BYTES];
 if (fread(h, 1, sizeof(h), f) == sizeof(h) && cdb_header_ok(h, db) && !fseek(f, 0, SEEK_END) && ftell(f) == (long)db->file_size) {
  db->file = f;   /* a cut or padded file is refused */
  return true;
 }
 fclose(f);
 memset(db, 0, sizeof(*db));
 return false;
}

BB_MENU_CODE void bb_cheatdb_close(bb_cheatdb *db)
{
 if (db->file) fclose(db->file);
 memset(db, 0, sizeof(*db));
}

/* Record i: its key, where its game table is (in the data) and its entry count. */
static __attribute__((noinline)) bool cdb_record(bb_cheatdb *db, uint32_t i, uint8_t *key, uint32_t *offset, uint32_t *entries)
{
 if (!db->file || i >= db->count) return false;
 uint8_t rec[BB_CHEATDB_MAX_KEY + 8];
 uint32_t len = db->key_len + 8;
 if (fseek(db->file, (long)(db->index_offset + (uint64_t)i * len), SEEK_SET) || fread(rec, 1, len, db->file) != len) return false;
 if (key) memcpy(key, rec, db->key_len);
 if (offset) *offset = cdb_le32(rec + db->key_len);
 if (entries) *entries = cdb_le32(rec + db->key_len + 4);
 return true;
}

BB_MENU_CODE bool bb_cheatdb_record(bb_cheatdb *db, uint32_t i, uint8_t *key) { return cdb_record(db, i, key, NULL, NULL); }
BB_MENU_CODE bool bb_cheatdb_entries(bb_cheatdb *db, uint32_t i, uint32_t *entries) { return cdb_record(db, i, NULL, NULL, entries); }

BB_MENU_CODE bool bb_cheatdb_find(bb_cheatdb *db, const uint8_t key[4], uint32_t *record)
{
 if (!db->file || db->key_len != 4) return false;
 uint32_t lo = 0, hi = db->count;
 while (lo < hi) {
  uint32_t mid = lo + (hi - lo) / 2;
  uint8_t k[4];
  if (!cdb_record(db, mid, k, NULL, NULL)) return false;
  int c = memcmp(k, key, 4);
  if (!c) { *record = mid; return true; }
  if (c < 0) lo = mid + 1; else hi = mid;
 }
 return false;
}

/* ---- a game's block table ---- */

static __attribute__((noinline)) bool cdb_table_ok(const bb_cheatdb *db, const cdb_game *g)
{
 uint32_t data = db->file_size - db->data_offset;
 for (uint32_t i = 0; i < g->nblocks; i++) {
  const block_t *b = &g->blocks[i];
  uint32_t next = i + 1 < g->nblocks ? b[1].first : g->entries;
  if (!i && b->first) return false;
  if (next <= b->first || next > g->entries || !b->text || b->text > BB_CHEATDB_MAX_BLOCK || !b->packed ||
      (uint64_t)b->offset + b->packed > data) return false;
 }
 return true;
}

static __attribute__((noinline)) bool cdb_game_load(bb_cheatdb *db, uint32_t record, cdb_game *g)
{
 uint32_t offset, entries;
 uint8_t head[8];
 memset(g, 0, sizeof(*g));
 if (!cdb_record(db, record, NULL, &offset, &entries) || !entries || (uint64_t)offset + 8 > db->file_size - db->data_offset) return false;
 if (fseek(db->file, (long)(db->data_offset + offset), SEEK_SET) || fread(head, 1, sizeof(head), db->file) != sizeof(head)) return false;
 uint32_t n = cdb_le32(head + 4);
 if (!n || n > BB_CHEATDB_MAX_BLOCKS) return false;
 uint8_t *raw = malloc(4 + (size_t)n * 20);
 g->blocks = calloc(n, sizeof(block_t));
 bool ok = raw && g->blocks && !fseek(db->file, (long)(db->data_offset + offset + 8), SEEK_SET) &&
           fread(raw + 4, 1, (size_t)n * 20, db->file) == (size_t)n * 20;
 if (ok) {
  memcpy(raw, head + 4, 4);   /* the CRC covers the count and the table */
  ok = (uint32_t)crc32(0, raw, 4 + n * 20) == cdb_le32(head);
 }
 for (uint32_t i = 0; ok && i < n; i++) {
  const uint8_t *r = raw + 4 + (size_t)i * 20;
  g->blocks[i] = (block_t){cdb_le32(r), cdb_le32(r + 4), cdb_le32(r + 8), cdb_le32(r + 12), cdb_le32(r + 16)};
 }
 free(raw);
 g->entries = entries; g->nblocks = n;
 if (ok && cdb_table_ok(db, g)) return true;
 free(g->blocks);
 memset(g, 0, sizeof(*g));
 return false;
}

/* ---- blocks ---- */

/* The block's text, read and inflated, its CRC checked, and split in place into [type][0][description][0][code][0]
 * per entry; exactly `want` entries or it is refused. */
static __attribute__((noinline)) char *cdb_block_text(bb_cheatdb *db, const block_t *b, uint32_t want)
{
 uint8_t *packed = malloc(b->packed);
 char *text = malloc((size_t)b->text + 1);
 uLongf got = b->text;
 bool ok = packed && text && !fseek(db->file, (long)(db->data_offset + b->offset), SEEK_SET) &&
           fread(packed, 1, b->packed, db->file) == b->packed &&
           uncompress((Bytef *)text, &got, packed, b->packed) == Z_OK && got == b->text &&
           (uint32_t)crc32(0, (const Bytef *)text, b->text) == b->crc;
 free(packed);
 char *p = text, *end = text + b->text;
 uint32_t n = 0;
 while (ok && p < end && n < want) {
  char *nl = memchr(p, '\n', (size_t)(end - p)), *t2 = nl && p[1] == '\t' ? memchr(p + 2, '\t', (size_t)(nl - p - 2)) : NULL;
  ok = t2 && t2 > p + 2 && t2 + 1 < nl && strchr("pcgn", p[0]);
  if (ok) { p[1] = 0; *t2 = 0; *nl = 0; p = nl + 1; n++; }
 }
 if (!ok || p != end || n != want) { free(text); return NULL; }
 text[b->text] = 0;
 return text;
}

static __attribute__((noinline)) uint32_t cdb_block_entries(const cdb_game *g, unsigned j)
{
 return (j + 1 < g->nblocks ? g->blocks[j + 1].first : g->entries) - g->blocks[j].first;
}

/* The block's text from the cache, inflating it (and dropping the one longest unused) when it is not there. */
static __attribute__((noinline)) char *cdb_get_block(bb_cheatlist *l, unsigned src, unsigned block)
{
 slot_t *use = &l->cache[0];
 for (int i = 0; i < CACHE_SLOTS; i++) {
  slot_t *s = &l->cache[i];
  if (s->text && s->src == src && s->block == block) { s->stamp = ++l->clock; return s->text; }
  if (!s->text || (use->text && s->stamp < use->stamp)) use = s;
 }
 char *text = cdb_block_text(&l->db, &l->src[src].blocks[block], cdb_block_entries(&l->src[src], block));
 if (!text) return NULL;
 free(use->text);
 *use = (slot_t){text, src, block, ++l->clock};
 return text;
}

/* Entry k of a block's text. */
static __attribute__((noinline)) const char *cdb_nth(const char *text, unsigned k, char *type, const char **code)
{
 while (k--) {
  text += 2;
  text += strlen(text) + 1;
  text += strlen(text) + 1;
 }
 *type = text[0];
 text += 2;
 *code = text + strlen(text) + 1;
 return text;
}

/* Entry `local` of source `src`: its description and code point into a cached block (valid until the cache moves on). */
static __attribute__((noinline)) const char *cdb_entry(bb_cheatlist *l, unsigned src, uint32_t local, char *type, const char **code)
{
 const cdb_game *g = &l->src[src];
 unsigned lo = 0, hi = g->nblocks - 1;
 while (lo < hi) {   /* the last block that starts at or before `local` */
  unsigned mid = (lo + hi + 1) / 2;
  if (g->blocks[mid].first <= local) lo = mid; else hi = mid - 1;
 }
 const char *text = cdb_get_block(l, src, lo);
 return text ? cdb_nth(text, local - g->blocks[lo].first, type, code) : NULL;
}

/* ---- the list ---- */

static __attribute__((noinline)) int cdb_cmp64(const void *a, const void *b)
{
 uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
 return x < y ? -1 : x > y;
}

static __attribute__((noinline)) bool cdb_has(const uint64_t *sorted, unsigned n, uint64_t h)
{
 return n && bsearch(&h, sorted, n, sizeof(h), cdb_cmp64);
}

/* Every entry of source s in order: its hash into cur[] (when asked) and whether it is kept (not hidden, not in
 * `seen`) into the map. */
static __attribute__((noinline)) bool cdb_sweep(bb_cheatlist *l, unsigned s, const uint64_t *hide, unsigned nhide,
 const uint64_t *seen, unsigned nseen, uint64_t *cur, uint32_t *kept)
{
 for (uint32_t local = 0; local < l->src[s].entries; local++) {
  char type;
  const char *code;
  if (!cdb_entry(l, s, local, &type, &code)) return false;
  uint64_t h = bb_cheat_hash(code);
  if (cur) cur[local] = h;
  if (cdb_has(hide, nhide, h) || cdb_has(seen, nseen, h)) continue;
  l->map[(*kept)++] = (uint32_t)s << 24 | local;
 }
 return true;
}

/* The rows that are shown: hidden codes and codes an earlier game already lists are left out. */
static __attribute__((noinline)) bool cdb_index(bb_cheatlist *l, const uint64_t *hide, unsigned nhide)
{
 uint32_t kept = 0;
 uint64_t *seen = NULL, *cur = NULL;
 unsigned nseen = 0;
 bool ok = true;
 l->map = malloc((size_t)l->total * sizeof(uint32_t));
 ok = l->map != NULL;
 for (unsigned s = 0; ok && s < l->nsrc; s++) {
  uint32_t first = kept;
  bool more = s + 1 < l->nsrc;
  cur = more ? malloc((size_t)l->src[s].entries * sizeof(uint64_t)) : NULL;
  ok = (!more || cur) && cdb_sweep(l, s, hide, nhide, seen, nseen, cur, &kept);
  if (ok && more) {   /* this game's codes join the ones later games are checked against */
   uint64_t *grown = realloc(seen, (size_t)(nseen + l->src[s].entries) * sizeof(uint64_t));
   ok = grown != NULL;
   if (ok) {
    memcpy(grown + nseen, cur, (size_t)l->src[s].entries * sizeof(uint64_t));
    nseen += l->src[s].entries;
    seen = grown;
    qsort(seen, nseen, sizeof(uint64_t), cdb_cmp64);
   }
  }
  free(cur);
  (void)first;
 }
 free(seen);
 if (ok && l->nsrc == 1 && kept == l->total) { free(l->map); l->map = NULL; }   /* every entry, in order */
 l->total = kept;
 return ok;
}

BB_MENU_CODE void bb_cheatlist_close(bb_cheatlist *l)
{
 if (!l) return;
 for (int i = 0; i < CACHE_SLOTS; i++) free(l->cache[i].text);
 for (unsigned i = 0; i < l->nsrc; i++) free(l->src[i].blocks);
 free(l->src); free(l->map); free(l->ring);
 bb_cheatdb_close(&l->db);
 free(l);
}

BB_MENU_CODE bb_cheatlist *bb_cheatlist_open(bb_cheatdb *db, const uint32_t *records, unsigned n, const uint64_t *hide, unsigned nhide,
 bool index)
{
 if (!n || n > SOURCES_MAX) return NULL;
 bb_cheatlist *l = calloc(1, sizeof(*l));
 if (!l) return NULL;
 l->src = calloc(n, sizeof(cdb_game));
 bool ok = l->src != NULL;
 for (unsigned i = 0; ok && i < n; i++) {
  ok = cdb_game_load(db, records[i], &l->src[i]);
  l->nsrc = i + 1;
  l->total += ok ? l->src[i].entries : 0;
 }
 l->db = *db;   /* from here on the list owns the file */
 if (ok && index) {
  l->ring = malloc(RING_ROWS * sizeof(row_t));
  ok = l->ring != NULL;
  for (int i = 0; ok && i < RING_ROWS; i++) l->ring[i].index = ~0u;
  if (ok && (n > 1 || nhide)) ok = cdb_index(l, hide, nhide);
 }
 if (ok) return l;
 memset(&l->db, 0, sizeof(l->db));   /* the caller still owns the file */
 bb_cheatlist_close(l);
 return NULL;
}

BB_MENU_CODE unsigned bb_cheatlist_count(const bb_cheatlist *l) { return l ? l->total : 0; }

/* Row i as (source, entry in the source). */
static __attribute__((noinline)) void cdb_where(const bb_cheatlist *l, unsigned i, unsigned *src, uint32_t *local)
{
 if (l->map) {
  *src = l->map[i] >> 24;
  *local = l->map[i] & 0xFFFFFFu;
  return;
 }
 unsigned s = 0;   /* no map: the games' entries follow each other */
 while (s + 1 < l->nsrc && i >= l->src[s].entries) i -= l->src[s++].entries;
 *src = s;
 *local = i;
}

BB_MENU_CODE const char *bb_cheatlist_row(bb_cheatlist *l, unsigned i, char *type)
{
 if (!l || !l->ring || i >= l->total) return NULL;
 row_t *r = &l->ring[i % RING_ROWS];
 if (r->index != i) {
  unsigned src;
  uint32_t local;
  const char *code;
  cdb_where(l, i, &src, &local);
  const char *desc = cdb_entry(l, src, local, &r->type, &code);
  if (!desc) return NULL;
  strncpy(r->desc, desc, sizeof(r->desc) - 1);
  r->desc[sizeof(r->desc) - 1] = 0;
  r->index = i;
 }
 if (type) *type = r->type;
 return r->desc;
}

BB_MENU_CODE char *bb_cheatlist_code(bb_cheatlist *l, unsigned i, char **desc)
{
 if (!l || i >= l->total) return NULL;
 unsigned src;
 uint32_t local;
 char type;
 const char *code;
 cdb_where(l, i, &src, &local);
 const char *d = cdb_entry(l, src, local, &type, &code);
 char *c = d ? strdup(code) : NULL;
 char *dd = c && desc ? strdup(d) : NULL;
 if (c && desc && !dd) { free(c); c = NULL; }
 if (desc) *desc = dd;
 return c;
}

BB_MENU_CODE bool bb_cheatlist_each(bb_cheatlist *l, bb_cheatlist_visit visit, void *user)
{
 if (!l) return false;
 for (unsigned v = 0; v < l->total; v++) {
  unsigned src;
  uint32_t local;
  char type;
  const char *code;
  cdb_where(l, v, &src, &local);
  const char *desc = cdb_entry(l, src, local, &type, &code);
  if (!desc) return false;
  if (!visit(user, v, bb_cheat_hash(code), desc, code, type)) return true;
 }
 return true;
}

BB_MENU_CODE const char *bb_cheatdb_type_note(char type)
{
 return type == 'c' ? "CodeBreaker" : type == 'n' ? "Game Genie" : type ? "GameShark" : "Cheat";
}

BB_MENU_CODE long bb_read_line(FILE *f, char **buf, size_t *room, size_t max)
{
 size_t n = 0;
 for (;;) {
  if (*room - n < 2) {
   size_t cap = *room ? *room * 2 : 256;
   char *grown = cap <= max + 2 ? realloc(*buf, cap) : NULL;
   if (!grown) {   /* too long (or no memory): skip the rest of the line */
    int ch;
    while ((ch = fgetc(f)) != EOF && ch != '\n') {}
    return *room >= max ? (long)max + 1 : -2;
   }
   *buf = grown; *room = cap;
  }
  if (!fgets(*buf + n, (int)(*room - n), f)) {
   if (ferror(f)) return -2;   /* a read error is not the end of the file: nothing read so far may be saved over it */
   break;
  }
  n += strlen(*buf + n);
  if (n && (*buf)[n - 1] == '\n') return (long)n;
 }
 return n ? (long)n : -1;
}

BB_MENU_CODE const char *bb_cheat_fold(const char *name, const char *prev)
{
 size_t d = 0;
 while (name[d] && name[d] == prev[d]) d++;
 if (!name[d] || !d) return name;
 size_t at = d;
 while (at && name[at - 1] != ' ') at--;
 for (int words = 0; words < 2 && at; words++) {
  at--;
  while (at && name[at - 1] != ' ') at--;
 }
 return name + at;
}
