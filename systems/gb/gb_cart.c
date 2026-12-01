/* Game Boy cartridge identity. GPL-2.0-or-later. */
#include "gb_cart.h"
#include "core/libgambatte/src/mem/cart_support.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include "cold_code.h"

/* A Game Boy file: all of it goes to the layout's gaps (docs/dev/loadable-core.md). */
BB_MENU_OBJECT;

/* CRC-32 (the zlib polynomial) with a 1 KiB table built on first use: no library, and fast enough for an 8 MiB
 * cartridge on the Old 3DS. */
uint32_t bb_gb_crc32(uint32_t crc, const void *data, size_t bytes)
{
 /* In the layout's data gaps, not the late zeroed state (about 3 KiB for every Game Boy file). */
 static uint32_t table[256] BB_MENU_DATA;
 if(!table[1])
  for(uint32_t i = 0; i < 256; ++i) {
   uint32_t c = i;
   for(unsigned k = 0; k < 8; ++k)
    c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
   table[i] = c;
  }
 const uint8_t *p = data;
 crc = ~crc;
 while(bytes--)
  crc = table[(crc ^ *p++) & 255] ^ (crc >> 8);
 return ~crc;
}

enum { ROM_BANK_BYTES = 16 * 1024, WINDOW_BYTES = 512, WINDOWS = 8 };

/* What the launcher lists is what the core loads: its own Sachen detector and type table (cart_support.h, the
 * functions its loader calls), plus the size rules below. Gambatte loads any bank-multiple file, even one with a
 * bad checksum or a cut body; the launcher is stricter on purpose so a damaged dump is reported, not run. */
enum { HEADER_OK, HEADER_UNSUPPORTED, HEADER_TRUNCATED, HEADER_OTHER };

/* listing: false only for whole-bank files within the size limit; the reasons for a refusal look at the header alone. */
static int header_state(const uint8_t *head, size_t length, uint64_t bytes, bool listing)
{
 if(length < BB_GB_HEADER_SIZE ||
    (listing && (bytes < ROM_BANK_BYTES || bytes > BB_GB_ROM_MAX || bytes % ROM_BANK_BYTES)))
  return HEADER_OTHER;

 /* A scrambled Sachen MMC1 header carries no usable checksum, type or size code: the core detects it by its logo. */
 if(length >= 0x1B4 && detectSachenMmc1(head, (unsigned)bytes))
  return HEADER_OK;

 /* The checksum also admits homebrew using its own logo. Gambatte counts
  * complete banks from the file, including non-power-of-two dumps. */
 uint8_t sum = 0;
 for(unsigned i = 0x134; i < 0x14d; ++i)
  sum = (uint8_t)(sum - head[i] - 1);
 if(sum != head[0x14d])
  return HEADER_OTHER;
 if(!cartSupportedType(head[0x147]))
  return HEADER_UNSUPPORTED;

 /* A dump shorter than its header says (a cut file) is damaged, not small. Size codes the table does not know
  * are not checked. */
 uint64_t declared = head[0x148] <= 8 ? (uint64_t)32 * 1024 << head[0x148] :
                     head[0x148] == 0x52 ? 72ull * ROM_BANK_BYTES :
                     head[0x148] == 0x53 ? 80ull * ROM_BANK_BYTES :
                     head[0x148] == 0x54 ? 96ull * ROM_BANK_BYTES : 0;
 return bytes >= declared ? HEADER_OK : HEADER_TRUNCATED;
}

static bool valid_header(const uint8_t *head, size_t length, uint64_t bytes)
{
 return header_state(head, length, bytes, true) == HEADER_OK;
}

/* The cartridge's block as the core lays it out (memptrs.cpp MemPtrs::reset), never less: ROM banks rounded up to a power
 * of two, the RAM banks the header asks for (cartridge.cpp: at most 16), eight work RAM banks (Color; two otherwise),
 * plus the core's own 16 KiB areas around them. */
size_t bb_gb_arena_cartridge_bytes(const unsigned char *head, size_t file_bytes)
{
 size_t banks = 1;
 while(banks * 16 * 1024 < file_bytes)
  banks *= 2;
 static const unsigned char ram_banks[6] = {1, 1, 1, 4, 16, 16};   /* header byte 0x149 */
 size_t ram = head[0x149] < sizeof(ram_banks) ? ram_banks[head[0x149]] : 16;
 return 0x4000 + banks * 0x4000 + 0x4000 + ram * 0x2000 + 8 * 0x1000 + 0x4000;
}

/* Everything else a session allocates, from the allocation inventory (tests/system_conformance/gb_arena.c, measured on the
 * host's 64-bit build, whose pointers and std::string are larger than the device's): see docs/dev/gb-memory.md. */
bool bb_gb_arena_extra_option(const char *word, size_t *bytes)
{
 static const char key[] = "arena_extra=";
 if(!word || strncmp(word, key, sizeof(key) - 1))
  return false;
 const char *v = word + sizeof(key) - 1;
 unsigned long mib = 0;
 if(!*v)
  return false;
 for(; *v; ++v) {
  if(*v < '0' || *v > '9' || mib > 1024)
   return false;
  mib = mib * 10 + (unsigned long)(*v - '0');
 }
 if(mib < 1 || mib > 1024)
  return false;
 *bytes = (size_t)mib << 20;
 return true;
}

size_t bb_gb_arena_bytes_from(const unsigned char *head, size_t file_bytes)
{
 return bb_gb_arena_cartridge_bytes(head, file_bytes) + BB_GB_ARENA_REST + BB_GB_ARENA_MARGIN;
}

bool bb_gb_arena_bytes(const char *path, size_t *bytes)
{
 FILE *file = path ? fopen(path, "rb") : NULL;
 if(!file)
  return false;
 unsigned char head[0x200];
 long size = fseek(file, 0, SEEK_END) ? -1 : ftell(file);
 size_t read = size > 0 && !fseek(file, 0, SEEK_SET) ? fread(head, 1, sizeof(head), file) : 0;
 fclose(file);
 if(size < 0 || read < BB_GB_HEADER_SIZE || size > BB_GB_ROM_MAX)
  return false;
 *bytes = bb_gb_arena_bytes_from(head, (size_t)size);
 return true;
}

/* Why a file that carries a Game Boy header is not run (draft wording, owner to approve); NULL when the reason is
 * not one of these two or the file is not a readable cartridge at all. */
const char *bb_gb_refusal(const char *path)
{
 const char *dot = path ? strrchr(path, '.') : NULL;
 if(!dot || (strcasecmp(dot, ".gb") && strcasecmp(dot, ".gbc")))
  return NULL;
 FILE *file = fopen(path, "rb");
 if(!file)
  return NULL;
 uint8_t head[0x200];
 long size = fseek(file, 0, SEEK_END) ? -1 : ftell(file);
 size_t read = size > 0 && !fseek(file, 0, SEEK_SET) ? fread(head, 1, sizeof(head), file) : 0;
 fclose(file);
 if(size < 0)
  return NULL;
 int state = header_state(head, read, (uint64_t)size, false);
 if(state == HEADER_UNSUPPORTED)
  return "This cartridge uses hardware BreadBox doesn't support yet.";
 return state == HEADER_TRUNCATED ? "This file is shorter than the game says. It may be damaged." : NULL;
}

/* The key is a fingerprint of the size and eight 512-byte windows spread over the file (the first covers the
 * header, the last the end), so listing a library reads a few kilobytes per cartridge and never the whole file.
 * Two files that differ only between the windows share a key; their states differ by the full-content CRC the
 * runner records, so one never loads the other's. */
typedef bool (*window_reader)(void *context, uint64_t offset, uint8_t *out, size_t bytes);

static bool fingerprint(window_reader read, void *context, uint64_t size, char key[BB_KEY_LEN])
{
 uint8_t window[WINDOW_BYTES];
 uint32_t crc = bb_gb_crc32(0, "BBGBID01", 8);
 uint8_t length[4] = {(uint8_t)size, (uint8_t)(size >> 8), (uint8_t)(size >> 16), (uint8_t)(size >> 24)};
 crc = bb_gb_crc32(crc, length, sizeof(length));
 for(unsigned i = 0; i < WINDOWS; ++i) {
  uint64_t offset = i == WINDOWS - 1 ? size - WINDOW_BYTES : size / WINDOWS * i / WINDOW_BYTES * WINDOW_BYTES;
  if(!read(context, offset, window, sizeof(window)))
   return false;
  crc = bb_gb_crc32(crc, window, sizeof(window));
 }
 snprintf(key, BB_KEY_LEN, "GB-%08lX", (unsigned long)crc);
 return true;
}

static bool read_file(void *context, uint64_t offset, uint8_t *out, size_t bytes)
{
 FILE *file = context;
 return !fseek(file, (long)offset, SEEK_SET) && fread(out, 1, bytes, file) == bytes;
}

static bool read_memory(void *context, uint64_t offset, uint8_t *out, size_t bytes)
{
 memcpy(out, (const uint8_t *)context + offset, bytes);
 return true;
}

/* The save family of a cartridge: a 128-bit digest of every byte the core is given (crc32, byte sum, position-
 * weighted sum and FNV-1a seeded with the length), written out whole as 26 base-32 characters after "GB3-", so
 * two different files never share a battery, clock or state file whatever their listing keys. The digest is
 * streamed: the runner hashes the bytes it holds, Home's Continue lookup hashes the file in chunks. */
void bb_gb_digest_begin(bb_gb_digest *d, size_t size)
{
 *d = (bb_gb_digest){.fnv = 2166136261u ^ (uint32_t)size, .size = size};
}

void bb_gb_digest_add(bb_gb_digest *d, const void *data, size_t bytes)
{
 const uint8_t *p = data;
 d->crc = bb_gb_crc32(d->crc, data, bytes);
 uint32_t sum = d->sum, weighted = d->weighted, fnv = d->fnv, at = d->at;
 for(size_t i = 0; i < bytes; ++i) {
  sum += p[i];
  weighted += ++at * p[i];
  fnv = (fnv ^ p[i]) * 16777619u;
 }
 d->sum = sum, d->weighted = weighted, d->fnv = fnv, d->at = at;
}

bool bb_gb_digest_key(const bb_gb_digest *d, char key[BB_KEY_LEN], uint32_t *crc_out)
{
 if(d->at != d->size || d->size < ROM_BANK_BYTES || d->size > BB_GB_ROM_MAX)
  return false;
 uint8_t digest[17] = {0};   /* 128 bits, then zero bits for the last character */
 const uint32_t words[4] = {d->crc, d->sum, d->weighted, d->fnv};
 for(unsigned i = 0; i < 4; ++i)
  for(unsigned b = 0; b < 4; ++b)
   digest[4 * i + b] = (uint8_t)(words[i] >> (8 * b));
 static const char alphabet[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
 memcpy(key, "GB3-", 4);
 for(unsigned i = 0; i < 26; ++i) {
  unsigned bit = i * 5;
  unsigned word = (unsigned)digest[bit / 8] << 8 | digest[bit / 8 + 1];
  key[4 + i] = alphabet[(word >> (11 - bit % 8)) & 31];
 }
 key[30] = 0;
 if(crc_out)
  *crc_out = d->crc;
 return true;
}

bool bb_gb_storage_key(const void *rom, size_t size, char key[BB_KEY_LEN], uint32_t *crc_out)
{
 if(!rom || size < ROM_BANK_BYTES || size > BB_GB_ROM_MAX)
  return false;
 bb_gb_digest d;
 bb_gb_digest_begin(&d, size);
 bb_gb_digest_add(&d, rom, size);
 return bb_gb_digest_key(&d, key, crc_out);
}

bool bb_gb_storage_key_path(const char *path, char key[BB_KEY_LEN], uint32_t *crc_out, bool (*cancel)(void *), void *arg)
{
 FILE *file = fopen(path, "rb");
 if(!file)
  return false;
 long size = fseek(file, 0, SEEK_END) ? -1 : ftell(file);
 enum { CHUNK = 16 * 1024 };
 uint8_t *chunk = malloc(CHUNK);   /* briefly, on Home's Continue worker: no static buffer */
 bb_gb_digest d;
 bool ok = chunk && size >= ROM_BANK_BYTES && size <= BB_GB_ROM_MAX && !fseek(file, 0, SEEK_SET);
 if(ok)
  bb_gb_digest_begin(&d, (size_t)size);
 for(size_t left = ok ? (size_t)size : 0; ok && left;) {
  size_t want = left < CHUNK ? left : CHUNK;
  if((cancel && cancel(arg)) || fread(chunk, 1, want, file) != want)
   ok = false;
  else
   bb_gb_digest_add(&d, chunk, want), left -= want;
 }
 fclose(file);
 free(chunk);
 return ok && bb_gb_digest_key(&d, key, crc_out);
}

static bool read_identity(const char *path, bb_content_id *id, char *error, size_t cap);

bool bb_gb_stamp_read(const char *path, bb_gb_stamp *stamp)
{
 struct stat st;
 if(!path || stat(path, &st))
  return false;
 stamp->size = st.st_size, stamp->mtime = st.st_mtime;
 return true;
}

static struct {
 char path[512], listed[BB_KEY_LEN], key[BB_KEY_LEN];
 bb_gb_stamp stamp;
 uint32_t crc;
} home;

/* The stamp is the one read BEFORE the bytes were hashed, so a file replaced while it was being read or played
 * never carries the old digest forward. */
void bb_gb_home_remember(const char *path, const bb_gb_stamp *before, const char *listed, const char *key, uint32_t crc)
{
 if(!path || !before || strlen(path) >= sizeof(home.path))
  return;
 memcpy(home.path, path, strlen(path) + 1);
 snprintf(home.listed, sizeof(home.listed), "%s", listed);
 snprintf(home.key, sizeof(home.key), "%s", key);
 home.stamp = *before, home.crc = crc;
}

bool bb_gb_home_key(const char *path, char key[BB_KEY_LEN], uint32_t *crc, bool (*cancel)(void *), void *arg)
{
 bb_gb_stamp stamp;
 bb_content_id listed = {0};
 if(!bb_gb_stamp_read(path, &stamp) || !read_identity(path, &listed, NULL, 0))
  return false;
 if(!home.key[0] || strcmp(home.path, path) || strcmp(home.listed, listed.key) ||
    home.stamp.size != stamp.size || home.stamp.mtime != stamp.mtime) {
  char fresh[BB_KEY_LEN];
  uint32_t fresh_crc;
  if(!bb_gb_storage_key_path(path, fresh, &fresh_crc, cancel, arg))
   return false;
  bb_gb_home_remember(path, &stamp, listed.key, fresh, fresh_crc);
 }
 memcpy(key, home.key, BB_KEY_LEN);
 *crc = home.crc;
 return true;
}

bool bb_gb_key_from_bytes(const void *rom, size_t size, char key[BB_KEY_LEN])
{
 return rom && size >= ROM_BANK_BYTES && size <= BB_GB_ROM_MAX && fingerprint(read_memory, (void *)rom, size, key);
}

static bool read_identity(const char *path, bb_content_id *id, char *error, size_t cap)
{
 FILE *file = fopen(path, "rb");
 if(!file) {
  snprintf(error, cap, "Could not open the cartridge.");
  return false;
 }

 uint8_t header[0x200];
 long size = fseek(file, 0, SEEK_END) ? -1 : ftell(file);
 size_t read = size > 0 && !fseek(file, 0, SEEK_SET) ?
               fread(header, 1, sizeof(header), file) : 0;
 if(size < 0 || !valid_header(header, read, (uint64_t)size)) {
  snprintf(error, cap, "Invalid Game Boy cartridge.");
  fclose(file);
  return false;
 }
 bool ok = fingerprint(read_file, file, (uint64_t)size, id->key);
 fclose(file);
 if(!ok) {
  snprintf(error, cap, "Could not read the complete cartridge.");
  return false;
 }
 /* The full-content CRC is taken by the runner from the bytes it gives the core (gb_retro.c). */
 id->crc = 0;
 return true;
}

bool bb_gb_accepts(const void *rom, size_t size)
{
 return rom && size >= BB_GB_HEADER_SIZE && valid_header(rom, size < 0x200 ? size : 0x200, size);
}

bool bb_gb_path_is_color(const char *path)
{
 unsigned char flag = 0;
 FILE *file = path ? fopen(path, "rb") : NULL;
 if(!file)
  return false;
 bool ok = !fseek(file, 0x143, SEEK_SET) && fread(&flag, 1, 1, file) == 1;
 fclose(file);
 return ok && (flag & 0x80);
}

/* A listed game's title is its file name without the extension. */
void bb_gb_title_from_name(const char *name, char *title, size_t cap)
{
 const char *dot = strrchr(name, '.');
 size_t len = dot ? (size_t)(dot - name) : strlen(name);
 if(len >= cap)
  len = cap - 1;
 memcpy(title, name, len);
 title[len] = 0;
}

void bb_gb_title_from_path(const char *path, char *title, size_t cap)
{
 const char *slash = strrchr(path, '/');
 bb_gb_title_from_name(slash ? slash + 1 : path, title, cap);
}

bb_probe_result bb_gb_probe(const bb_probe_input *in, bb_entry *out)
{
 /* The catalog and play log need distinct keys even for ROMs with identical
  * headers: a few windows of the file, never the whole of it. With a path the
  * file's first 512 bytes decide (a Sachen header lies beyond the registry's
  * 0x150), without one only the header the registry read can. */
 bb_content_id id = {0};
 if(in->path) {
  if(!read_identity(in->path, &id, NULL, 0))
   return BB_PROBE_NO;
  memcpy(out->key, id.key, sizeof(out->key));
 } else if(!valid_header(in->head, in->head_len, in->size))
  return BB_PROBE_NO;

 bb_gb_title_from_name(in->name, out->title, sizeof(out->title));
 return BB_PROBE_YES;
}

bool bb_gb_identify(const char *path, const bb_entry *entry, bb_content_id *id,
                   char *error, size_t cap)
{
 (void)entry;
 return read_identity(path, id, error, cap);
}
