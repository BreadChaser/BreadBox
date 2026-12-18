/* A loadable core: a system's libretro core linked on its own at a fixed address inside the executable arena,
 * stored in RomFS and copied there when one of its games starts (core.mk <id>_CORE_LOADABLE_KIB, tools/build/core-loadable.py,
 * docs/dev/loadable-core.md). GPL-2.0-or-later.
 *
 * The image starts with this header. It names the app it was linked against (the app's identity, a digest of the
 * app's loaded bytes written into the app after its link), where it must sit and how large it is, where its code is,
 * its C++ static constructor and destructor arrays, the libretro entry table and a CRC-32 of the whole image.
 * Everything is checked before a byte runs: a core from another build is refused, never run, because its calls into
 * the app go to that build's addresses; a changed or damaged image is refused by its CRC. */
#ifndef BB_CORE_BLOB_H
#define BB_CORE_BLOB_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define BB_CORE_BLOB_MAGIC 0x42434242u   /* "BBCB" little-endian */
#define BB_CORE_BLOB_FORMAT 2u
#define BB_CORE_BLOB_ID_BYTES 16u
/* The libretro entries in the order of tools/build/retro-bindings.py ENTRIES (the generator checks the count). */
#define BB_CORE_BLOB_ENTRIES 21u

typedef struct {
 uint32_t magic, format, header_bytes, entries;
 uint8_t app_id[BB_CORE_BLOB_ID_BYTES];
 uint32_t base;          /* the address the image was linked for and is copied to */
 uint32_t file_bytes;    /* the image in RomFS: code, constants, initialized data (header included) */
 uint32_t mem_bytes;     /* file_bytes plus the zeroed statics behind it */
 uint32_t init_start, init_end, fini_start, fini_end;   /* arrays of function addresses inside the image */
 uint32_t entry[BB_CORE_BLOB_ENTRIES];
 uint32_t text_start, text_end;   /* the image's code: every entry and every array element points into it */
 uint32_t image_crc;     /* CRC-32 (zlib) of the file_bytes of the image with this field zero */
} bb_core_blob_header;

typedef enum {
 BB_BLOB_OK, BB_BLOB_SHORT, BB_BLOB_MAGIC, BB_BLOB_FORMAT, BB_BLOB_APP, BB_BLOB_BASE, BB_BLOB_SIZE, BB_BLOB_ARRAYS,
 BB_BLOB_ENTRY, BB_BLOB_CHANGED, BB_BLOB_EXEC, BB_BLOB_OPEN, BB_BLOB_CRC
} bb_blob_status;

/* Distinct identities for cores linked at the same address against one app.
 * System IDs occupy 2–8 ASCII bytes, padded with zeros, as in core-loadable.py. */
static inline void bb_core_blob_image_id(uint8_t out[BB_CORE_BLOB_ID_BYTES],
                                         const uint8_t app_id[BB_CORE_BLOB_ID_BYTES], const char *id)
{
 memcpy(out, app_id, BB_CORE_BLOB_ID_BYTES);
 bool stamped = false;
 for(unsigned i = 0; i < BB_CORE_BLOB_ID_BYTES; i++)
  stamped |= app_id[i] != 0;
 if(!stamped)
  return;
 for(unsigned i = 0; i < BB_CORE_BLOB_ID_BYTES && id[i]; i++)
  out[i] ^= (uint8_t)id[i];
 for(unsigned i = 0; i < BB_CORE_BLOB_ID_BYTES; i++)
  if(out[i])
   return;
 out[BB_CORE_BLOB_ID_BYTES - 1] = 1;
}

/* A function address in [lo, hi): ARM code is word aligned; a Thumb address has bit 0 set and is halfword aligned. */
static inline bool bb_core_blob_code(uint32_t f, uint32_t lo, uint32_t hi)
{
 uint32_t at = f & ~(uint32_t)1;
 return at >= lo && at < hi && ((f & 1) ? !(at & 1) : !(at & 3));
}

/* Whether a header read from a file of file_bytes may be copied to base and run there: everything it names lies
 * inside [base, base + span), the image fits, and it was linked against this app (id). */
static inline bb_blob_status bb_core_blob_check(const bb_core_blob_header *h, size_t file_bytes, uintptr_t base,
                                                size_t span, const uint8_t id[BB_CORE_BLOB_ID_BYTES])
{
 if(file_bytes < sizeof(*h))return BB_BLOB_SHORT;
 if(h->magic != BB_CORE_BLOB_MAGIC)return BB_BLOB_MAGIC;
 if(h->format != BB_CORE_BLOB_FORMAT || h->header_bytes != sizeof(*h) || h->entries != BB_CORE_BLOB_ENTRIES)
  return BB_BLOB_FORMAT;
 bool known = false;
 for(unsigned i = 0; i < BB_CORE_BLOB_ID_BYTES; i++)
  known |= id[i] != 0;
 for(unsigned i = 0; i < BB_CORE_BLOB_ID_BYTES; i++)
  if(!known || h->app_id[i] != id[i])return BB_BLOB_APP;   /* an app whose identity was never written runs no core */
 if(h->base != base)return BB_BLOB_BASE;
 if(h->file_bytes != file_bytes || h->file_bytes < sizeof(*h) || h->mem_bytes < h->file_bytes || h->mem_bytes > span)
  return BB_BLOB_SIZE;
 uint32_t lo = h->base + (uint32_t)sizeof(*h), hi = h->base + h->file_bytes;
 if(h->text_start < lo || h->text_start >= h->text_end || h->text_end > hi)return BB_BLOB_ENTRY;
 const uint32_t a[4] = {h->init_start, h->init_end, h->fini_start, h->fini_end};
 for(unsigned i = 0; i < 4; i++)
  if(a[i] < h->text_end || a[i] > hi || (a[i] & 3))return BB_BLOB_ARRAYS;   /* the arrays follow the code */
 if(h->init_end < h->init_start || h->fini_end < h->fini_start)return BB_BLOB_ARRAYS;
 for(unsigned i = 0; i < BB_CORE_BLOB_ENTRIES; i++)
  if(!bb_core_blob_code(h->entry[i], h->text_start, h->text_end))return BB_BLOB_ENTRY;
 return BB_BLOB_OK;
}

/* Every function address in the constructor/destructor arrays of a copied image (image: where its first byte is in
 * this process; on the 3DS that is base itself) is code of the image: checked after the copy, before any of them runs. */
static inline bool bb_core_blob_arrays_inside(const bb_core_blob_header *h, const unsigned char *image)
{
 const uint32_t from[2] = {h->init_start, h->fini_start}, to[2] = {h->init_end, h->fini_end};
 for(unsigned k = 0; k < 2; k++)
  for(uint32_t at = from[k]; at < to[k]; at += 4) {
   const unsigned char *w = image + (at - h->base);
   uint32_t f = (uint32_t)w[0] | (uint32_t)w[1] << 8 | (uint32_t)w[2] << 16 | (uint32_t)w[3] << 24;
   if(!bb_core_blob_code(f, h->text_start, h->text_end))return false;
  }
 return true;
}

/* CRC-32, the zlib polynomial, four bits at a time (a 64-byte table). Start with 0. */
static inline uint32_t bb_core_blob_crc(uint32_t crc, const unsigned char *p, size_t n)
{
 static const uint32_t nibble[16] = {
  0x00000000u, 0x1db71064u, 0x3b6e20c8u, 0x26d930acu, 0x76dc4190u, 0x6b6b51f4u, 0x4db26158u, 0x5005713cu,
  0xedb88320u, 0xf00f9344u, 0xd6d6a3e8u, 0xcb61b38cu, 0x9b64c2b0u, 0x86d3d2d4u, 0xa00ae278u, 0xbdbdf21cu};
 crc = ~crc;
 while(n--) {
  crc ^= *p++;
  crc = (crc >> 4) ^ nibble[crc & 15];
  crc = (crc >> 4) ^ nibble[crc & 15];
 }
 return ~crc;
}

/* The CRC of an image in place, its header's CRC field counted as zero. */
static inline uint32_t bb_core_blob_image_crc(const unsigned char *image, size_t file_bytes)
{
 const size_t at = offsetof(bb_core_blob_header, image_crc);
 const unsigned char zero[4] = {0, 0, 0, 0};
 uint32_t crc = bb_core_blob_crc(0, image, at);
 crc = bb_core_blob_crc(crc, zero, 4);
 return bb_core_blob_crc(crc, image + at + 4, file_bytes - at - 4);
}

/* Reads an image of file_bytes through read (short counts mean failure) into image, the place base names in this process
 * (on the 3DS the same address): the header first and checked, then the rest in chunks, then the CRC of the whole image,
 * the zeroed statics cleared and the constructor arrays checked. Anything but BB_BLOB_OK leaves image zeroed where it
 * was written. */
static inline bb_blob_status bb_core_blob_read(size_t (*read)(void *, void *, size_t), void *ctx, size_t file_bytes,
                                               unsigned char *image, uintptr_t base, size_t span,
                                               const uint8_t id[BB_CORE_BLOB_ID_BYTES])
{
 bb_core_blob_header h;
 if(file_bytes < sizeof(h))return BB_BLOB_SHORT;
 if(file_bytes > span)return BB_BLOB_SIZE;
 if(read(ctx, &h, sizeof(h)) != sizeof(h))return BB_BLOB_SHORT;
 bb_blob_status st = bb_core_blob_check(&h, file_bytes, base, span, id);
 if(st != BB_BLOB_OK)return st;
 memcpy(image, &h, sizeof(h));
 for(size_t at = sizeof(h); at < file_bytes;) {
  size_t n = file_bytes - at > 65536 ? 65536 : file_bytes - at;
  if(read(ctx, image + at, n) != n) {
   memset(image, 0, at + n);
   return BB_BLOB_SHORT;
  }
  at += n;
 }
 unsigned char extra;
 if(read(ctx, &extra, 1) != 0) {   /* the file grew after its size was taken */
  memset(image, 0, file_bytes);
  return BB_BLOB_CHANGED;
 }
 if(memcmp(image, &h, sizeof(h)) || bb_core_blob_image_crc(image, file_bytes) != h.image_crc) {
  memset(image, 0, file_bytes);
  return BB_BLOB_CRC;
 }
 memset(image + file_bytes, 0, h.mem_bytes - file_bytes);
 if(!bb_core_blob_arrays_inside(&h, image)) {
  memset(image, 0, h.mem_bytes);
  return BB_BLOB_ARRAYS;
 }
 return BB_BLOB_OK;
}

/* SNES-enabled builds share one out-of-line copy across their device loaders. */
bb_blob_status bb_core_blob_read_shared(size_t (*read)(void *, void *, size_t), void *ctx, size_t file_bytes,
                                      unsigned char *image, uintptr_t base, size_t span,
                                      const uint8_t id[BB_CORE_BLOB_ID_BYTES]);
#endif
