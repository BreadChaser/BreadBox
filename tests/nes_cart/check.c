#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#include "../common/cart_unpacks.h"
#include "nes_cart.h"
#include "nes_header.h"

static bb_content_id identify(const char *path)
{
 bb_content_id id;
 char error[80];
 assert(bb_nes_identify(path, NULL, &id, error, sizeof(error)));
 return id;
}

static bool recognized(const char *path)
{
 bb_entry entry;
 bb_probe_input input = {.path = path, .name = path};
 return bb_nes_probe(&input, &entry) == BB_PROBE_YES;
}

static void verify_headers(void)
{
 uint8_t bytes[BB_NES_HEADER_BYTES] = {'N','E','S',0x1a,1,1,0x16};
 bb_nes_header h;
 enum { FILE_SIZE = BB_NES_HEADER_BYTES + 512 + 16384 + 8192 };
 assert(bb_nes_header_read(bytes, sizeof(bytes), FILE_SIZE, &h));
 assert(h.mapper == 1 && h.trainer_bytes == 512 && h.prg_bytes == 16384 && h.chr_bytes == 8192);
 assert(!bb_nes_header_read(bytes, sizeof(bytes), FILE_SIZE - 1, &h));
 bytes[7] = 0x08;
 bytes[8] = 0x21;
 bytes[9] = 1;
 assert(bb_nes_header_read(bytes, sizeof(bytes), FILE_SIZE + 256 * 16384, &h));
 assert(h.nes20 && h.prg_bytes == 257 * 16384 && h.mapper == 257 && h.submapper == 2);
 bytes[8] = 0;
 bytes[9] = 0xff;
 bytes[4] = (13 << 2) | 1;   /* 3 x 8192, exponent encoding */
 bytes[5] = 13 << 2;
 assert(bb_nes_header_read(bytes, sizeof(bytes), FILE_SIZE + 8192, &h));
 assert(h.prg_bytes == 24576 && h.chr_bytes == 8192 && !bb_nes_layout_supported(&h));
 bytes[4] = 0xfc;
 assert(!bb_nes_header_read(bytes, sizeof(bytes), BB_NES_MAX_FILE_BYTES, &h));
}

static void verify_size_fields(void)
{
 uint8_t bytes[BB_NES_HEADER_BYTES] = {'N','E','S',0x1a,1,1,0,8};
 bb_entry entry;
 bb_probe_input input = {.name = ".nes", .head = bytes, .head_len = sizeof(bytes)};
 input.size = sizeof(bytes) + BB_NES_PRG_BANK_BYTES + BB_NES_CHR_BANK_BYTES;
 assert(bb_nes_probe(&input, &entry) == BB_PROBE_YES && !strcmp(entry.title, ".nes"));
 bytes[12] = 3;   /* Dendy is a distinct timing mode. */
 assert(bb_nes_probe(&input, &entry) == BB_PROBE_NO);
 bytes[12] = 0;

 /* Exercise every exponent/multiplier byte pair, with neither, either or
  * both banks in exponent format. No allocations or mapped data are needed. */
 input.size = BB_NES_MAX_FILE_BYTES;
 for(unsigned high = 0; high < 4; high++) {
  bytes[9] = (high & 1 ? 0x0f : 0) | (high & 2 ? 0xf0 : 0);
  for(unsigned prg = 0; prg < 256; prg++) {
   for(unsigned chr = 0; chr < 256; chr++) {
    bytes[4] = prg;
    bytes[5] = chr;
    uint64_t p = (high & 1) ? (UINT64_C(2) * (prg % 4) + 1) << (prg / 4) :
                              prg * BB_NES_PRG_BANK_BYTES;
    uint64_t c = (high & 2) ? (UINT64_C(2) * (chr % 4) + 1) << (chr / 4) :
                              chr * BB_NES_CHR_BANK_BYTES;
    bool expected = (!(high & 1) || prg / 4 <= 24) && (!(high & 2) || chr / 4 <= 24) &&
                    p && p % BB_NES_PRG_BANK_BYTES == 0 && c % BB_NES_CHR_BANK_BYTES == 0 &&
                    p + c <= input.size - sizeof(bytes);
    assert((bb_nes_probe(&input, &entry) == BB_PROBE_YES) == expected);
   }
  }
 }
}


int main(void)
{
 const char *same="Same [USA].zip";
 assert(recognized(same) && full_reads==0);
 bb_content_id id=identify(same),again,legacy_id;
 assert(bb_nes_cart_read(same,&again,&legacy_id,NULL,NULL,NULL,NULL,NULL));
 assert(!strcmp(id.key,again.key) && full_reads==1);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 bb_nes_owner owner;
 assert(bb_nes_cart_read_owned(same,&again,&legacy_id,NULL,NULL,NULL,&owner,NULL,NULL) && full_reads==1);
#endif
 bb_launch launch={.path=same,.id=id};
 size_t bytes;
 void *rom=bb_nes_read(&launch,&bytes,NULL,NULL);
 assert(rom && full_reads==2);
 free(rom);
 replace_same_stamp(same);
 again=identify(same);
 assert(strcmp(id.key,again.key) && full_reads==3);
 verify_headers();
 verify_size_fields();
 bb_content_id original = identify("Game [USA].nes"), copy = identify("Game [USA].zip"), different = identify("Other [Rev 1].zip");
 assert(!strcmp(original.key, copy.key) && original.crc == copy.crc);
 assert(strcmp(original.key, different.key) && original.crc != different.crc);
 assert(bb_nes_pal_name("cart (europe).NES") && bb_nes_pal_name("cart [e].nes"));
 assert(bb_nes_pal_name("cart (uK).nes") && bb_nes_pal_name("cart (Scandinavia).nes"));
 assert(!bb_nes_pal_name("(Europe)/cart.nes") && !bb_nes_pal_name("cart (USA, Europe).nes"));
 assert(!bb_nes_pal_name("cart (Evil).nes"));
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 uint8_t plain[16], member[16];
 assert(bb_nes_import_header("fixture.nes", plain));
 assert(bb_nes_import_header("valid.zip", member) && !memcmp(plain, member, 16));
 assert(!bb_nes_import_header("wrong-crc.zip", member));
 assert(!bb_nes_import_header("ambiguous.zip", member));
 assert(!bb_nes_import_header("truncated.zip", member));
#endif
 bb_content_id raw = identify("fixture.nes"), zipped = identify("valid.zip");
 assert(!strcmp(raw.key, zipped.key) && raw.crc == zipped.crc);
 bb_probe_input input = {.path = "valid.zip", .name = "valid.zip"};
 bb_entry entry;
 assert(bb_nes_probe(&input, &entry) == BB_PROBE_YES && !strcmp(entry.title, "Original"));
 assert(!recognized("empty.zip") && !recognized("ambiguous.zip") && !recognized("not-a-game.zip"));
 assert(!recognized("oversize.zip") && !recognized("truncated.zip"));

 size_t raw_bytes, zip_bytes;
 bb_launch first = {.path = "fixture.nes", .id = raw}, second = {.path = "valid.zip", .id = zipped};
 bb_content_id old_raw, old_zip;
 bb_entry raw_title, zip_title;
 void *a = bb_nes_read(&first, &raw_bytes, &old_raw, &raw_title);
 void *b = bb_nes_read(&second, &zip_bytes, &old_zip, &zip_title);
 assert(!strcmp(raw_title.title, "fixture") && !strcmp(zip_title.title, "Original"));
 assert(!strcmp(zip_title.key, entry.key) && strcmp(raw_title.key,zip_title.key));
 assert(old_raw.crc == old_zip.crc && !strcmp(old_raw.key, old_zip.key));
 assert(a && b && raw_bytes == zip_bytes && !memcmp(a, b, raw_bytes));
 assert(old_raw.crc == crc32(0, a, (uInt)raw_bytes));
 uint32_t crc = (uint32_t)crc32(0, (uint8_t *)a + BB_NES_HEADER_BYTES, (uInt)raw_bytes - BB_NES_HEADER_BYTES);
 char legacy[BB_KEY_LEN];
 snprintf(legacy, sizeof(legacy), "NES-CART-%08lX", (unsigned long)crc);
 assert(crc == raw.crc && !strcmp(legacy, raw.key));
 free(b);
 free(a);

 second.path = "wrong-crc.zip";
 assert(!bb_nes_read(&second, &zip_bytes, NULL, NULL) && !zip_bytes);
 second.path = "replaced.zip";
 assert(!bb_nes_read(&second, &zip_bytes, NULL, NULL) && !zip_bytes);
 puts("NES raw and ZIP cartridge identity, archive validation and NES 2.0 header sizes PASS");
}
