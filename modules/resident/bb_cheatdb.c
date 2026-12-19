#ifdef BB_RESIDENT_MODULE_BUILD
#define bb_cheat_fold mod_bb_cheat_fold
#define bb_cheat_hash mod_bb_cheat_hash
#define bb_cheatdb_close mod_bb_cheatdb_close
#define bb_cheatdb_entries mod_bb_cheatdb_entries
#define bb_cheatdb_find mod_bb_cheatdb_find
#define bb_cheatdb_find_extended mod_bb_cheatdb_find_extended
#define bb_cheatdb_find_checked mod_bb_cheatdb_find_checked
#define bb_cheatdb_open mod_bb_cheatdb_open
#define bb_cheatdb_open_list mod_bb_cheatdb_open_list
#define bb_cheatdb_open_next mod_bb_cheatdb_open_next
#define bb_cheatdb_record mod_bb_cheatdb_record
#define bb_cheatdb_set_packs mod_bb_cheatdb_set_packs
#define bb_cheatdb_type_note mod_bb_cheatdb_type_note
#define bb_cheatdb_verify mod_bb_cheatdb_verify
#define bb_cheatlist_close mod_bb_cheatlist_close
#define bb_cheatlist_code mod_bb_cheatlist_code
#define bb_cheatlist_count mod_bb_cheatlist_count
#define bb_cheatlist_each mod_bb_cheatlist_each
#define bb_cheatlist_open mod_bb_cheatlist_open
#define bb_cheatlist_row mod_bb_cheatlist_row
#endif
/* Reader for the bundled cheat lists (include/breadbox/bb_cheatdb.h). Cold menu code: never in a frame. */
#include "bb_cheatdb.h"
#include "bb_paths.h"
#ifdef BB_CHEAT_EXTENDED_KEY
#include "../../systems/nes/nes_cheat_code.h"
#endif
#include "cold_code.h"
BB_MENU_OBJECT;   /* all menu code: its strings and tables go to the linker gaps */
#ifdef __3DS__
#endif
#include <ctype.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#ifndef BB_RESIDENT_MODULE_BUILD
#include <zlib.h>
#endif

#ifdef BB_RESIDENT_MODULE_BUILD
#include "resident_module.h"
extern const bb_resident_imports *mod_imports(void);
extern void *mod_malloc(size_t size);
extern void *mod_calloc(size_t n, size_t size);
extern void *mod_realloc(void *p, size_t size);
extern void mod_free(void *p);
#define PROBE_MENU_CODE
#define PROBE_MENU_CONST
#define PROBE_LATE_BSS
#undef errno
#define errno (*mod_imports()->room2_cheat_io->error())
#undef fopen
#define fopen(...) mod_imports()->room2_cheat_io->fopen(__VA_ARGS__)
#undef fread
#define fread(...) mod_imports()->room2_cheat_io->fread(__VA_ARGS__)
#undef fseek
#define fseek(...) mod_imports()->room2_cheat_io->fseek(__VA_ARGS__)
#undef ftell
#define ftell(...) mod_imports()->room2_cheat_io->ftell(__VA_ARGS__)
#undef fclose
#define fclose(...) mod_imports()->room2_cheat_io->fclose(__VA_ARGS__)
#undef fgetc
#define fgetc(...) mod_imports()->room2_cheat_io->fgetc(__VA_ARGS__)
#undef fgets
#define fgets(...) mod_imports()->room2_cheat_io->fgets(__VA_ARGS__)
#undef feof
#define feof(...) mod_imports()->room2_cheat_io->feof(__VA_ARGS__)
#undef ferror
#define ferror(...) mod_imports()->room2_cheat_io->ferror(__VA_ARGS__)
#undef fileno
#define fileno(...) mod_imports()->room2_cheat_io->fileno(__VA_ARGS__)
#undef fstat
#define fstat(...) mod_imports()->room2_cheat_io->fstat(__VA_ARGS__)
#undef fprintf
#define fprintf(...) mod_imports()->room2_cheat_io->fprintf(__VA_ARGS__)
#undef fputs
#define fputs(...) mod_imports()->room2_cheat_io->fputs(__VA_ARGS__)
#undef fwrite
#define fwrite(...) mod_imports()->room2_cheat_io->fwrite(__VA_ARGS__)
#undef mkdir
#define mkdir(...) mod_imports()->room2_cheat_io->mkdir(__VA_ARGS__)
#undef strdup
#define strdup(...) mod_imports()->room2_cheat_io->strdup(__VA_ARGS__)
#undef remove
#define remove(...) mod_imports()->room2_cheat_io->remove(__VA_ARGS__)
#undef strncpy
#define strncpy(...) mod_imports()->room2_cheat_io->strncpy(__VA_ARGS__)
#undef strpbrk
#define strpbrk(...) mod_imports()->room2_cheat_io->strpbrk(__VA_ARGS__)
#undef bsearch
#define bsearch(...) mod_imports()->room2_cheat_io->bsearch(__VA_ARGS__)
#undef qsort
#define qsort(...) mod_imports()->room2_cheat_io->qsort(__VA_ARGS__)
#undef snprintf
#define snprintf(...) mod_imports()->room2_cheat_io->snprintf(__VA_ARGS__)
#undef sscanf
#define sscanf(...) mod_imports()->room2_cheat_io->sscanf(__VA_ARGS__)
#undef crc32
#define crc32(...) mod_imports()->room2_cheat_io->crc32(__VA_ARGS__)
#undef uncompress
#define uncompress(...) mod_imports()->room2_cheat_io->uncompress(__VA_ARGS__)
#undef bbp_make_folders
#define bbp_make_folders(...) mod_imports()->room2_cheat_io->bbp_make_folders(__VA_ARGS__)
#undef bbp_path
#define bbp_path(...) mod_imports()->room2_cheat_io->bbp_path(__VA_ARGS__)
#undef bbp_playthrough_path
#define bbp_playthrough_path(...) mod_imports()->room2_cheat_io->bbp_playthrough_path(__VA_ARGS__)
#undef safe_begin
#define safe_begin(...) mod_imports()->room2_cheat_io->safe_begin(__VA_ARGS__)
#undef safe_finish
#define safe_finish(...) mod_imports()->room2_cheat_io->safe_finish(__VA_ARGS__)
#undef safe_recover
#define safe_recover(...) mod_imports()->room2_cheat_io->safe_recover(__VA_ARGS__)
#undef safe_text_open
#define safe_text_open(...) mod_imports()->room2_cheat_io->safe_text_open(__VA_ARGS__)
#undef safe_text_recover_prepare
#define safe_text_recover_prepare(...) mod_imports()->room2_cheat_io->safe_text_recover_prepare(__VA_ARGS__)

#undef toupper
#define toupper(...) mod_imports()->room2_cheat_io->toupper(__VA_ARGS__)
#define malloc mod_malloc
#define calloc mod_calloc
#define realloc mod_realloc
#define free mod_free
#else
#define PROBE_MENU_CODE BB_MENU_CODE
#define PROBE_MENU_CONST BB_MENU_CONST
#define PROBE_LATE_BSS BB_LATE_BSS
#endif

#define HEADER_BYTES 32u
#define CACHE_SLOTS 3
#define RING_ROWS 16
#define SOURCES_MAX 255
#define CHECK_READ_BYTES (16u << 10)
#define CHECK_DATA_SPANS 4u

typedef struct {
 uint32_t start, size, used;
 uint8_t bytes[CHECK_READ_BYTES];
} read_span;
struct bb_cheatdb_read_cache {
 uint32_t clock;
 read_span index, data[CHECK_DATA_SPANS];
};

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

PROBE_MENU_CODE bool bb_cheatdb_open(bb_cheatdb *db, const char *path)
{
 memset(db, 0, sizeof(*db));
 db->source = BB_CHEATDB_BUILTIN;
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

static uint8_t pack_current PROBE_LATE_BSS, pack_previous PROBE_LATE_BSS;

PROBE_MENU_CODE void bb_cheatdb_set_packs(unsigned current, unsigned previous)
{
 pack_current = (uint8_t)current;
 pack_previous = (uint8_t)previous;
}

PROBE_MENU_CODE bool bb_cheatdb_open_next(bb_cheatdb *db, const char *builtin_path, unsigned *next)
{
 if (pack_current && *next < BB_CHEATDB_BUILTIN) {
  const char *name = strrchr(builtin_path, '/');
  name = name ? name + 1 : builtin_path;
  unsigned bit = !strcmp(name, "ps1.bbc") ? BB_CHEAT_PACK_PS1 :
                 !strcmp(name, "gba.bbc") ? BB_CHEAT_PACK_GBA :
                 !strcmp(name, "gb.bbc") ? BB_CHEAT_PACK_GB :
#ifdef BB_CHEAT_EXTENDED_KEY
                 !strcmp(name, "nes.bbc") ? BB_CHEAT_PACK_NES :
#endif
                 0;
  if (pack_current & bit) {
   for (; *next < BB_CHEATDB_BUILTIN;) {
    unsigned source = (*next)++;
    if (source == BB_CHEATDB_PREVIOUS && !(pack_previous & bit)) continue;
    char path[96];
    snprintf(path, sizeof(path), "%s/cheats-%s", source == BB_CHEATDB_PACK ? BBP_DATA_CURRENT_DIR : BBP_DATA_PREVIOUS_DIR, name);
    if (bb_cheatdb_open(db, path) && db->file_size <= BB_CHEAT_PACK_MAX) {
     db->source = source;
     return true;
    }
    bb_cheatdb_close(db);
   }
  }
 }
 if (*next > BB_CHEATDB_BUILTIN) return false;
 *next = BB_CHEATDB_BUILTIN + 1;
 return bb_cheatdb_open(db, builtin_path);
}

PROBE_MENU_CODE bool bb_cheatdb_open_list(bb_cheatdb *db, const char *builtin_path)
{
 unsigned next = BB_CHEATDB_PACK;
 return bb_cheatdb_open_next(db, builtin_path, &next);
}

static __attribute__((noinline)) void cdb_release(bb_cheatdb *db)
{
 if (db->file) fclose(db->file);
 free(db->read_cache);
}

PROBE_MENU_CODE void bb_cheatdb_close(bb_cheatdb *db)
{
 cdb_release(db);
 memset(db, 0, sizeof(*db));
}

static bool read_range(FILE *file, uint32_t offset, void *out, size_t size)
{
 return !fseek(file, (long)offset, SEEK_SET) && fread(out, 1, size, file) == size;
}

static bool in_span(const read_span *span, uint32_t offset, size_t size)
{
 return offset >= span->start && (uint64_t)offset + size <= (uint64_t)span->start + span->size;
}

static __attribute__((noinline)) bool read_cached(bb_cheatdb *db, uint32_t offset, void *out, size_t size)
{
 struct bb_cheatdb_read_cache *cache = db->read_cache;
 if (!cache) return read_range(db->file, offset, out, size);
 bool index = offset < db->data_offset;
 uint32_t end = index ? db->data_offset : db->file_size;
 if ((uint64_t)offset + size > end) return false;
 if (size > CHECK_READ_BYTES) return read_range(db->file, offset, out, size);
 read_span *spans = index ? &cache->index : cache->data;
 read_span *span = spans;
 for (unsigned i = 0; i < (index ? 1u : CHECK_DATA_SPANS); i++) {
  read_span *part = &spans[i];
  if (in_span(part, offset, size)) { span = part; break; }
  if (part->used < span->used) span = part;
 }
 if (!in_span(span, offset, size)) {
  /* A table follows its packed blocks. Leave room behind the table read for those blocks. */
  uint32_t start = offset;
  if (!index && size <= CHECK_READ_BYTES * 3 / 4) {
   uint32_t behind = offset - db->data_offset;
   start -= behind < CHECK_READ_BYTES / 4 ? behind : CHECK_READ_BYTES / 4;
  }
  uint32_t length = end - start < CHECK_READ_BYTES ? end - start : CHECK_READ_BYTES;
  span->size = 0;
  if (!read_range(db->file, start, span->bytes, length)) return false;
  span->start = start;
  span->size = length;
 }
 span->used = ++cache->clock;
 memcpy(out, span->bytes + (offset - span->start), size);
 return true;
}

/* Record i: its key, where its game table is (in the data) and its entry count. */
static __attribute__((noinline)) bool cdb_record(bb_cheatdb *db, uint32_t i, uint8_t *key, uint32_t *offset, uint32_t *entries)
{
 if (!db->file || i >= db->count) return false;
 uint8_t rec[BB_CHEATDB_MAX_KEY + 8];
 uint32_t len = db->key_len + 8;
 if (!read_cached(db, db->index_offset + i * len, rec, len)) return false;
 if (key) memcpy(key, rec, db->key_len);
 if (offset) *offset = cdb_le32(rec + db->key_len);
 if (entries) *entries = cdb_le32(rec + db->key_len + 4);
 return true;
}

PROBE_MENU_CODE bool bb_cheatdb_record(bb_cheatdb *db, uint32_t i, uint8_t *key)
{
 uint32_t offset, entries;
 return cdb_record(db, i, key, &offset, &entries) &&
        (db->source == BB_CHEATDB_BUILTIN || (entries && (uint64_t)offset + 8 <= db->file_size - db->data_offset));
}
PROBE_MENU_CODE bool bb_cheatdb_entries(bb_cheatdb *db, uint32_t i, uint32_t *entries) { return cdb_record(db, i, NULL, NULL, entries); }

#ifdef BB_CHEAT_EXTENDED_KEY
#define CDB_KEY_WIDTH width
static __attribute__((noinline)) int find_binary(bb_cheatdb *db, const uint8_t *key, unsigned width,
                                                 uint32_t *record)
#else
#define CDB_KEY_WIDTH 4
PROBE_MENU_CODE int bb_cheatdb_find_checked(bb_cheatdb *db, const uint8_t key[4], uint32_t *record)
#endif
{
 if (!db->file || db->key_len != CDB_KEY_WIDTH) return -1;
 uint32_t lo = 0, hi = db->count;
 while (lo < hi) {
  uint32_t mid = lo + (hi - lo) / 2;
#ifdef BB_CHEAT_EXTENDED_KEY
  uint8_t k[16];
#else
  uint8_t k[4];
#endif
  uint32_t offset, entries;
  if (!cdb_record(db, mid, k, &offset, &entries) ||
      (db->source != BB_CHEATDB_BUILTIN && (!entries || (uint64_t)offset + 8 > db->file_size - db->data_offset)))
   return -1;
  int c = memcmp(k, key, CDB_KEY_WIDTH);
  if (!c) { *record = mid; return 1; }
  if (c < 0) lo = mid + 1; else hi = mid;
 }
 return 0;
}
#undef CDB_KEY_WIDTH

#ifdef BB_CHEAT_EXTENDED_KEY
PROBE_MENU_CODE int bb_cheatdb_find_checked(bb_cheatdb *db, const uint8_t key[4], uint32_t *record)
{
 return find_binary(db, key, 4, record);
}

PROBE_MENU_CODE int bb_cheatdb_find_extended(bb_cheatdb *db, const uint8_t key[16], uint32_t *record)
{
 if(db->file_size > 1u << 20)return -1;
 return find_binary(db, key, 16, record);
}
#endif

PROBE_MENU_CODE bool bb_cheatdb_find(bb_cheatdb *db, const uint8_t key[4], uint32_t *record)
{
 return bb_cheatdb_find_checked(db, key, record) > 0;
}

/* ---- a game's block table ---- */

static __attribute__((noinline)) bool cdb_table_ok(const bb_cheatdb *db, const cdb_game *g)
{
 uint32_t data = db->file_size - db->data_offset;
 for (uint32_t i = 0; i < g->nblocks; i++) {
  const block_t *b = &g->blocks[i];
  uint32_t next = i + 1 < g->nblocks ? b[1].first : g->entries;
  if (!i && b->first) return false;
  if (next <= b->first || next > g->entries || !b->text || b->text > BB_CHEATDB_MAX_BLOCK || !b->packed || b->packed > BB_CHEATDB_MAX_BLOCK + 64 ||
      (uint64_t)b->offset + b->packed > data) return false;
 }
 return true;
}

static __attribute__((noinline)) bool cdb_game_table(bb_cheatdb *db, uint32_t offset, uint32_t entries, cdb_game *g)
{
 uint8_t head[8];
 memset(g, 0, sizeof(*g));
 if (!entries || (uint64_t)offset + 8 > db->file_size - db->data_offset) return false;
 if (!read_cached(db, db->data_offset + offset, head, sizeof(head))) return false;
 uint32_t n = cdb_le32(head + 4);
 if (!n || n > BB_CHEATDB_MAX_BLOCKS || (uint64_t)offset + 8 + n * 20 > db->file_size - db->data_offset) return false;
 uint8_t *raw = malloc(4 + (size_t)n * 20);
 g->blocks = calloc(n, sizeof(block_t));
 bool ok = raw && g->blocks;
 if (ok) {
  size_t length = (size_t)n * 20;
  ok = db->read_cache ? read_cached(db, db->data_offset + offset + 8, raw + 4, length) :
       fread(raw + 4, 1, length, db->file) == length;
 }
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

static __attribute__((noinline)) bool cdb_game_load(bb_cheatdb *db, uint32_t record, cdb_game *g)
{
 uint32_t offset, entries;
 return cdb_record(db, record, NULL, &offset, &entries) && cdb_game_table(db, offset, entries, g);
}

/* ---- blocks ---- */

/* The block's text, read and inflated, its CRC checked, and split in place into [type][0][description][0][code][0]
 * per entry; exactly `want` entries or it is refused. */
static __attribute__((noinline)) char *cdb_block_text(bb_cheatdb *db, const block_t *b, uint32_t want, const char *types)
{
 uint8_t *packed = malloc(b->packed);
 char *text = malloc((size_t)b->text + 1);
 unsigned long got = b->text;
 bool ok = packed && text && read_cached(db, db->data_offset + b->offset, packed, b->packed) &&
           uncompress((unsigned char *)text, &got, packed, b->packed) == 0 && got == b->text &&
           (uint32_t)crc32(0, (const unsigned char *)text, b->text) == b->crc;
 free(packed);
 if (!ok) { free(text); return NULL; }
 char *p = text, *end = text + b->text;
 uint32_t n = 0;
 while (ok && p < end && n < want) {
  char *nl = memchr(p, '\n', (size_t)(end - p));
  char *t2 = nl && nl - p > 2 && p[1] == '\t' ? memchr(p + 2, '\t', (size_t)(nl - p - 2)) : NULL;
  ok = t2 && t2 > p + 2 && t2 + 1 < nl && p[0] && strchr(types, p[0]) && t2 - p - 2 < BB_CHEATDB_ROW_TEXT;
  for (char *ch = p + 2; ok && ch < nl; ch++)
   if (ch != t2 && (unsigned char)*ch < 32) ok = false;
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

#ifdef BB_CHEAT_EXTENDED_KEY
static bool cdb_nes_layout(const uint8_t key[16])
{
 uint32_t prg=cdb_le32((uint8_t[]){key[7],key[6],key[5],key[4]});
 uint32_t chr=cdb_le32((uint8_t[]){key[11],key[10],key[9],key[8]});
 return prg && !(prg % BB_NES_PRG_BANK_BYTES) && !(chr % BB_NES_CHR_BANK_BYTES) &&
        key[12]==0 && key[14]<=15 && key[15]<=1 &&
        (uint64_t)prg+chr+BB_NES_HEADER_BYTES+512u*key[15]<=BB_NES_MAX_FILE_BYTES;
}

static bool cdb_nes_rows(const char *row,uint32_t entries)
{
 for(uint32_t i=0;i<entries;i++){
  char type=*row;
  const char *desc=row+2, *code=desc+strlen(desc)+1;
  if(!bb_nes_cheat_parse(code,NULL) || type!=(strchr(code,':')?'r':'n'))return false;
  row=code+strlen(code)+1;
 }
 return true;
}
#endif

static bool cdb_verify_record(bb_cheatdb *db, const char *types, bb_cheatdb_cursor *cursor, bool (*yield)(void))
{
 uint8_t key[BB_CHEATDB_MAX_KEY];
 uint32_t offset, entries;
 if (!cdb_record(db, cursor->record, key, &offset, &entries) || entries > BB_CHEAT_PACK_ENTRIES ||
     (cursor->record && memcmp(cursor->key, key, db->key_len) >= 0)) return false;
#ifdef BB_CHEAT_EXTENDED_KEY
 if(!strcmp(types,"nr") && !cdb_nes_layout(key))return false;
#endif
 cdb_game g;
 if (!cdb_game_table(db, offset, entries, &g)) return false;
 bool ok = cursor->block < g.nblocks;
 while (ok && cursor->block < g.nblocks) {
  unsigned j = cursor->block;
  char *text = cdb_block_text(db, &g.blocks[j], cdb_block_entries(&g, j), types);
  ok = text != NULL;
#ifdef BB_CHEAT_EXTENDED_KEY
  if(ok && !strcmp(types,"nr"))ok=cdb_nes_rows(text,cdb_block_entries(&g,j));
#endif
  free(text);
  if (ok) cursor->block++;
  if (yield && yield()) break;
 }
 free(g.blocks);
 if (ok && cursor->block == g.nblocks) {
  memcpy(cursor->key, key, db->key_len);
  cursor->record++;
  cursor->block = 0;
 }
 return ok;
}

#ifdef BB_RESIDENT_MODULE_BUILD
#else
PROBE_MENU_CODE
#endif
enum bb_cheatdb_check bb_cheatdb_verify(const char *path, const char *types, unsigned key_len,
 bb_cheatdb_cursor *cursor, bool (*yield)(void))
{
 bb_cheatdb *db = &cursor->db;
 errno = 0;
 if (!db->file) {
  if (!bb_cheatdb_open(db, path)) return errno ? BB_CHEATDB_IO : BB_CHEATDB_DAMAGE;
  db->read_cache = calloc(1, sizeof(*db->read_cache));
  errno = 0;   /* without the cache the strict reader still works */
 }
 enum bb_cheatdb_check result = BB_CHEATDB_DAMAGE;
 if (db->count && db->file_size <= BB_CHEAT_PACK_MAX && (!key_len || db->key_len == key_len)) {
  do {
   if (cursor->record == db->count) { result = BB_CHEATDB_VALID; break; }
   if (!cdb_verify_record(db, types, cursor, yield)) {
    result = BB_CHEATDB_DAMAGE;
    if (errno == ENOMEM || ferror(db->file)) result = BB_CHEATDB_IO;
    break;
   }
   result = BB_CHEATDB_MORE;
  } while (!yield || !yield());
  if (cursor->record == db->count) result = BB_CHEATDB_VALID;
 }
 if (result != BB_CHEATDB_MORE) bb_cheatdb_close(db);
 return result;
}

static __attribute__((noinline)) char *cdb_list_block_text(bb_cheatdb *db, const block_t *block, uint32_t entries)
{
#ifdef BB_CHEAT_EXTENDED_KEY
 if(db->key_len==16)return cdb_block_text(db,block,entries,"nr");
#endif
 return cdb_block_text(db, block, entries, "pcgn");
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
 char *text = cdb_list_block_text(&l->db, &l->src[src].blocks[block], cdb_block_entries(&l->src[src], block));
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

PROBE_MENU_CODE void bb_cheatlist_close(bb_cheatlist *l)
{
 if (!l) return;
 for (int i = 0; i < CACHE_SLOTS; i++) free(l->cache[i].text);
 for (unsigned i = 0; i < l->nsrc; i++) free(l->src[i].blocks);
 free(l->src); free(l->map); free(l->ring);
 bb_cheatdb_close(&l->db);
 free(l);
}

PROBE_MENU_CODE bb_cheatlist *bb_cheatlist_open(bb_cheatdb *db, const uint32_t *records, unsigned n, const uint64_t *hide, unsigned nhide,
 bool index)
{
 if (!n || n > SOURCES_MAX) return NULL;
 bb_cheatlist *l = calloc(1, sizeof(*l));
 if (!l) return NULL;
 l->src = calloc(n, sizeof(cdb_game));
 bool ok = l->src != NULL;
 unsigned blocks = 0;
 for (unsigned i = 0; ok && i < n; i++) {
  ok = cdb_game_load(db, records[i], &l->src[i]);
  l->nsrc = i + 1;
  uint32_t limit = db->source == BB_CHEATDB_BUILTIN ? 0xFFFFFFu : BB_CHEAT_PACK_ENTRIES;
  blocks += l->src[i].nblocks;
  ok = ok && l->src[i].entries <= limit - l->total &&
       (db->source == BB_CHEATDB_BUILTIN || blocks <= BB_CHEATDB_MAX_BLOCKS);
  if (ok) l->total += l->src[i].entries;
 }
 l->db = *db;   /* from here on the list owns the file */
 if (ok && index) {
  l->ring = malloc(RING_ROWS * sizeof(row_t));
  ok = l->ring != NULL;
  for (int i = 0; ok && i < RING_ROWS; i++) l->ring[i].index = ~0u;
  if (ok && (n > 1 || nhide)) ok = cdb_index(l, hide, nhide);
 }
 if (ok && db->source != BB_CHEATDB_BUILTIN && (!index || (n == 1 && !nhide))) {
  for (unsigned i = 0; ok && i < l->nsrc; i++)
   for (unsigned j = 0; ok && j < l->src[i].nblocks; j++)
    ok = cdb_get_block(l, i, j) != NULL;
 }
 if (ok) return l;
 memset(&l->db, 0, sizeof(l->db));   /* the caller still owns the file */
 bb_cheatlist_close(l);
 return NULL;
}

PROBE_MENU_CODE unsigned bb_cheatlist_count(const bb_cheatlist *l) { return l ? l->total : 0; }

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

PROBE_MENU_CODE const char *bb_cheatlist_row(bb_cheatlist *l, unsigned i, char *type)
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

PROBE_MENU_CODE char *bb_cheatlist_code(bb_cheatlist *l, unsigned i, char **desc)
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

PROBE_MENU_CODE bool bb_cheatlist_each(bb_cheatlist *l, bb_cheatlist_visit visit, void *user)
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

PROBE_MENU_CODE const char *bb_cheatdb_type_note(char type)
{
#ifdef BB_CHEAT_EXTENDED_KEY
 if(type=='r')return "Cheat";
#endif
 return type == 'c'  ? "CodeBreaker" : type == 'n' ? "Game Genie" : type ? "GameShark" : "Cheat";
}

PROBE_MENU_CODE const char *bb_cheat_fold(const char *name, const char *prev)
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
