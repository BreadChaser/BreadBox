/* Game Boy cartridge identity. GPL-2.0-or-later. */
#ifndef BB_GB_CART_H
#define BB_GB_CART_H

#include "bb_system.h"
#include <string.h>
#include <strings.h>

#define BB_GB_HEADER_SIZE 0x150
#define BB_GB_ROM_MAX (8 * 1024 * 1024)
bb_probe_result bb_gb_probe(const bb_probe_input *, bb_entry *);
/* True when the launcher lists this cartridge: its header, size and mapper are ones the core loads. */
void bb_gb_title_from_name(const char *name, char *title, size_t cap);
void bb_gb_title_from_path(const char *path, char *title, size_t cap);
/* Why a file with a Game Boy header does not start (draft wording), or NULL. */
const char *bb_gb_refusal(const char *path);
/* The memory one session of this cartridge needs, as one block (the core's session arena, gb_mem.c): the cartridge's
 * array as the core lays it out, everything else the core allocates at its largest (the allocation inventory), and a
 * margin. head: the first 0x150 bytes or more. */
size_t bb_gb_arena_bytes_from(const unsigned char *head, size_t file_bytes);
size_t bb_gb_arena_cartridge_bytes(const unsigned char *head, size_t file_bytes);
/* The dev remote's load option `arena_extra=<MiB>` (1..1024): a remote launch asks for that much more than the cartridge
 * needs, to see a refused launch on a console that has the room. True and *bytes set for that word; false otherwise. */
bool bb_gb_arena_extra_option(const char *word, size_t *bytes);
/* The rest of a session at its largest, and the margin on top (docs/dev/gb-memory.md). */
enum { BB_GB_ARENA_REST = 320 * 1024, BB_GB_ARENA_MARGIN = 128 * 1024 };
/* The rewind history (New 3DS, its own block outside the arena, taken after it: sys_gb.c run). Not part of the bound. */
enum { BB_GB_REWIND_BYTES = 2 * 1024 * 1024, BB_GB_OLD_REWIND_BYTES = 1024 * 1024 };
bool bb_gb_arena_bytes(const char *path, size_t *bytes);
bool bb_gb_accepts(const void *rom, size_t size);
/* True when the cartridge's header (0x143) says it runs in color; only original Game Boy games take a palette. */
bool bb_gb_path_is_color(const char *path);
uint32_t bb_gb_crc32(uint32_t crc, const void *data, size_t bytes);
/* The same fingerprint over bytes already in memory (the ones given to the core). */
/* The save family key (128-bit digest) and full CRC-32 of every byte given to the core (see gb_cart.c). */
typedef struct {uint32_t crc, sum, weighted, fnv, at; size_t size;} bb_gb_digest;
typedef struct {char *key; uint32_t *crc; char *sampled;} gb_zip_home;
typedef enum { GB_ZIP_HOME, GB_ZIP_ARENA, GB_ZIP_COLOR, GB_ZIP_KEY, GB_ZIP_SAMPLE, GB_ZIP_TITLE, GB_ZIP_PROBE } gb_zip_op;
typedef struct {
 uint8_t head[512];
 char leaf[512];
 size_t size;
 uint32_t crc;
} bb_gb_member;
static inline bool bb_gb_zip_path(const char *path)
{
 const char *ext=path?strrchr(path,'.'):NULL;
 return ext && !strcasecmp(ext,".zip");
}
#if defined(__3DS__) || defined(BB_CART_ZIP_TEST) || defined(BB_RESIDENT_MODULE_BUILD)
int bb_gb_archive(const char *,gb_zip_op,void *,void *,size_t,bool (*)(void *),void *);
bool bb_gb_zip_read(const char *,bb_gb_member *,void *,size_t,bb_gb_digest *,bool (*)(void *),void *);
#else
#define bb_gb_archive(...) (-1)
/* Standalone core fixtures without a ZIP library. */
static inline bool bb_gb_zip_read(const char *p,bb_gb_member *m,void *d,size_t n,bb_gb_digest *h,bool (*c)(void *),void *a)
{
 (void)p;(void)m;(void)d;(void)n;(void)h;(void)c;(void)a;
 return false;
}
#endif
void bb_gb_digest_begin(bb_gb_digest *, size_t size);
void bb_gb_digest_add(bb_gb_digest *, const void *data, size_t bytes);
bool bb_gb_digest_key(const bb_gb_digest *, char key[BB_KEY_LEN], uint32_t *crc);
bool bb_gb_storage_key(const void *rom, size_t size, char key[BB_KEY_LEN], uint32_t *crc);
/* The same key from a file, read in chunks (Home's Continue lookup); false when cancelled or unreadable. */
/* Home's Continue lookup: the family of a listed file. A remembered answer is only a hint (the runner hashes the
 * bytes it runs and decides the files it opens); it is reused while the file's size, time and listing key stand. */
typedef struct {long long size, mtime;} bb_gb_stamp;
bool bb_gb_stamp_read(const char *path, bb_gb_stamp *);
void bb_gb_home_remember(const char *path, const bb_gb_stamp *before, const char *listed, const char *key, uint32_t crc);
bool bb_gb_home_key(const char *path, char key[BB_KEY_LEN], uint32_t *crc, bool (*cancel)(void *), void *arg);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
typedef struct { char title[17]; bool color; } bb_gb_caption;
void bb_gb_caption_read(const uint8_t *header,bb_gb_caption *);
bool bb_gb_sample(const char *,bb_content_id *,bb_gb_caption *);
bool bb_gb_home_keys(const char *,char key[BB_KEY_LEN],uint32_t *,char sampled[BB_KEY_LEN],
 bb_gb_caption *,bool (*cancel)(void *),void *);
#endif
bool bb_gb_storage_key_path(const char *path, char key[BB_KEY_LEN], uint32_t *crc, bool (*cancel)(void *), void *arg);
bool bb_gb_key_from_bytes(const void *rom, size_t size, char key[BB_KEY_LEN]);
bool bb_gb_identify(const char *, const bb_entry *, bb_content_id *, char *, size_t);

#endif
