/* The loadable core's header checks and reader (include/breadbox/core_blob.h): every refusal path, and that a refused
 * image leaves nothing behind. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "core_blob.h"

enum { BASE = 0x881000u, SPAN = 0x7f000u, FILE_BYTES = 0x3000u, MEM_BYTES = 0x5000u };
static const uint8_t ID[16] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
static unsigned char file[FILE_BYTES + 16];
static size_t file_size;

static bb_core_blob_header *head(void) { return (bb_core_blob_header *)file; }

static void put32(uint32_t at, uint32_t v) { memcpy(file + (at - BASE), &v, 4); }
static void seal(void);

/* The header's CRC of the image as it is now (core-loadable.py writes it the same way). */
static void seal(void)
{
 head()->image_crc = 0;
 head()->image_crc = bb_core_blob_image_crc(file, FILE_BYTES);
}

static void make(void)
{
 memset(file, 0xA5, sizeof(file));
 bb_core_blob_header h = {.magic = BB_CORE_BLOB_MAGIC, .format = BB_CORE_BLOB_FORMAT, .header_bytes = sizeof(h),
                          .entries = BB_CORE_BLOB_ENTRIES, .base = BASE, .file_bytes = FILE_BYTES, .mem_bytes = MEM_BYTES,
                          .init_start = BASE + 0x2000, .init_end = BASE + 0x2008, .fini_start = BASE + 0x2008,
                          .fini_end = BASE + 0x200c};
 memcpy(h.app_id, ID, sizeof(ID));
 for(unsigned i = 0; i < BB_CORE_BLOB_ENTRIES; i++)
  h.entry[i] = BASE + 0x100 + 4 * i;
 h.entry[3] |= 1;   /* a Thumb function */
 h.text_start = BASE + 0x100;
 h.text_end = BASE + 0x1000;   /* constants 0x1000.., the arrays at 0x2000 */
 memcpy(file, &h, sizeof(h));
 put32(BASE + 0x2000, BASE + 0x400);
 put32(BASE + 0x2004, BASE + 0x500 + 1);
 put32(BASE + 0x2008, BASE + 0x600);
 file_size = FILE_BYTES;
 seal();
}

static bb_blob_status check(void) { return bb_core_blob_check(head(), file_size, BASE, SPAN, ID); }

typedef struct { size_t at, fail_at; } reader;
static size_t largest_request, requests;
static size_t read_file(void *ctx, void *dst, size_t n)
{
 reader *r = ctx;
 requests++;
 if(n > largest_request)largest_request = n;
 size_t left = file_size + 16 - r->at;   /* the backing array is larger than the "file": growth is visible */
 size_t end = r->at + n;
 if(r->fail_at && end > r->fail_at)
  n = r->fail_at > r->at ? r->fail_at - r->at : 0;
 if(n > left)n = left;
 if(r->at >= file_size && !r->fail_at)n = 0;   /* end of the file */
 memcpy(dst, file + r->at, n);
 r->at += n;
 return n;
}

static unsigned char image[MEM_BYTES];
static bb_blob_status load(size_t fail_at)
{
 reader r = {0, fail_at};
 memset(image, 0x5A, sizeof(image));
 return bb_core_blob_read(read_file, &r, file_size, image, BASE, SPAN, ID);
}

static bool zero(size_t from, size_t to)
{
 for(size_t i = from; i < to; i++)
  if(image[i])return false;
 return true;
}

int main(void)
{
 make();
 assert(check() == BB_BLOB_OK);
 /* Each header field that would let a byte of a wrong image run. */
 make(); head()->magic ^= 1; assert(check() == BB_BLOB_MAGIC);
 make(); head()->format = 1; assert(check() == BB_BLOB_FORMAT);
 make(); head()->header_bytes = 8; assert(check() == BB_BLOB_FORMAT);
 make(); head()->entries = BB_CORE_BLOB_ENTRIES - 1; assert(check() == BB_BLOB_FORMAT);
 make(); head()->app_id[15] ^= 0x80; assert(check() == BB_BLOB_APP);   /* another build of the app */
 {
  uint8_t none[16] = {0};
  make(); memset(head()->app_id, 0, 16);
  assert(bb_core_blob_check(head(), file_size, BASE, SPAN, none) == BB_BLOB_APP);   /* identity never written */
 }
 make(); head()->base += 0x1000; assert(check() == BB_BLOB_BASE);
 make(); file_size = FILE_BYTES - 4; assert(check() == BB_BLOB_SIZE);   /* a cut file */
 make(); head()->mem_bytes = FILE_BYTES - 4; assert(check() == BB_BLOB_SIZE);
 make(); head()->mem_bytes = SPAN + 4096; assert(check() == BB_BLOB_SIZE);
 make(); head()->init_start = BASE; assert(check() == BB_BLOB_ARRAYS);   /* inside the header */
 make(); head()->fini_end = BASE + FILE_BYTES + 4; assert(check() == BB_BLOB_ARRAYS);
 make(); head()->init_end = BASE + 0x2006; assert(check() == BB_BLOB_ARRAYS);
 make(); head()->init_end = BASE + 0x1ffc; assert(check() == BB_BLOB_ARRAYS);
 make(); head()->entry[7] = BASE + FILE_BYTES; assert(check() == BB_BLOB_ENTRY);
 make(); head()->entry[0] = BASE + 0x10; assert(check() == BB_BLOB_ENTRY);
 make(); head()->entry[5] = BASE + 0x102; assert(check() == BB_BLOB_ENTRY);   /* misaligned ARM entry */
 make(); head()->entry[5] = 0; assert(check() == BB_BLOB_ENTRY);
 make(); file_size = 8; assert(check() == BB_BLOB_SHORT);

 make(); head()->entry[2] = BASE + 0x1800; assert(check() == BB_BLOB_ENTRY);   /* constants, not code */
 make(); head()->text_end = BASE + FILE_BYTES + 4; assert(check() == BB_BLOB_ENTRY);
 make(); head()->text_start = BASE + 0x40; assert(check() == BB_BLOB_ENTRY);   /* the header is not code */
 make(); head()->init_start = BASE + 0xff0; assert(check() == BB_BLOB_ARRAYS);   /* arrays inside the code */
 make(); head()->entry[3] = BASE + 0x102; assert(check() == BB_BLOB_ENTRY);   /* ARM on a halfword */
 assert(bb_core_blob_crc(0, (const unsigned char *)"123456789", 9) == 0xcbf43926u);   /* zlib's CRC-32 */

 /* The reader: a good image is copied and its statics cleared, in a few large requests (one per 64 KiB at most,
  * never byte by byte: each request is a file-system call on the 3DS). */
 make();
 requests = largest_request = 0;
 assert(load(0) == BB_BLOB_OK);
 assert(largest_request == 65536 || largest_request == FILE_BYTES - sizeof(bb_core_blob_header));
 assert(requests <= 3 + FILE_BYTES / 65536);
 assert(!memcmp(image, file, FILE_BYTES) && zero(FILE_BYTES, MEM_BYTES));
 /* Short reads in the header and in the body: refused, nothing left written. */
 make(); assert(load(10) == BB_BLOB_SHORT);
 make(); assert(load(0x1800) == BB_BLOB_SHORT && zero(0, 0x1800));
 /* A short read mid-way leaves nothing of the image: the header is zero, so no entry can be reached. */
 assert(((bb_core_blob_header *)image)->magic == 0 && ((bb_core_blob_header *)image)->entry[0] == 0);
 make(); assert(load(FILE_BYTES - 1) == BB_BLOB_SHORT && zero(0, FILE_BYTES));
 /* The file grew after its size was taken. */
 make();
 {
  reader r = {0, FILE_BYTES + 8};
  memset(image, 0x5A, sizeof(image));
  assert(bb_core_blob_read(read_file, &r, file_size, image, BASE, SPAN, ID) == BB_BLOB_CHANGED && zero(0, FILE_BYTES));
 }
 /* A constructor that points outside the image's code. */
 make(); put32(BASE + 0x2004, BASE + FILE_BYTES + 0x100); seal(); assert(load(0) == BB_BLOB_ARRAYS && zero(0, MEM_BYTES));
 make(); put32(BASE + 0x2008, 0); seal(); assert(load(0) == BB_BLOB_ARRAYS && zero(0, MEM_BYTES));
 make(); put32(BASE + 0x2004, BASE + 0x1500); seal(); assert(load(0) == BB_BLOB_ARRAYS && zero(0, MEM_BYTES));   /* constants */
 make(); put32(BASE + 0x2000, BASE + 0x402); seal(); assert(load(0) == BB_BLOB_ARRAYS);   /* misaligned ARM */
 make(); put32(BASE + 0x2004, BASE + 0x502 + 1); seal(); assert(load(0) == BB_BLOB_OK);   /* Thumb on a halfword */
 /* The same size, one byte different (a damaged or replaced file): refused by the CRC, nothing left. */
 make(); file[0x1234] ^= 0x40; assert(load(0) == BB_BLOB_CRC && zero(0, FILE_BYTES));
 make(); head()->image_crc ^= 1; assert(load(0) == BB_BLOB_CRC);
 /* Larger than the room, refused before a byte is read. */
 make(); file_size = SPAN + 4; assert(load(0) == BB_BLOB_SIZE);
 /* A wrong header is refused before the body is read: the image area is untouched. */
 make(); head()->app_id[0] ^= 1; assert(load(0) == BB_BLOB_APP && image[0] == 0x5A && image[FILE_BYTES] == 0x5A);
 /* 50 loads in a row: same result each time (the reader allocates nothing). */
 for(int i = 0; i < 50; i++) {
  make();
  assert(load(0) == BB_BLOB_OK && !memcmp(image, file, FILE_BYTES));
 }
 puts("core-blob: header checks, refusals and reader pass");
 return 0;
}
