/* Shared iNES and NES 2.0 header decoding. GPL-2.0-or-later. */
#ifndef BB_NES_HEADER_H
#define BB_NES_HEADER_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

enum {
 BB_NES_HEADER_BYTES = 16, BB_NES_MAX_FILE_BYTES = 16 * 1024 * 1024,
 BB_NES_PRG_BANK_BYTES = 16 * 1024, BB_NES_CHR_BANK_BYTES = 8 * 1024
};
enum bb_nes_region { BB_NES_REGION_AUTO, BB_NES_REGION_NTSC, BB_NES_REGION_PAL, BB_NES_REGION_DENDY };

typedef struct {
 uint32_t prg_bytes, chr_bytes;
 unsigned mapper, submapper;
 unsigned flags6, flags7, trainer_bytes;
 bool nes20;
 enum bb_nes_region region;
} bb_nes_header;

static inline enum bb_nes_region bb_nes_header_region(const uint8_t *data, bool nes20)
{
 if(nes20) {
  switch(data[12] & 3) {
   case 0: return BB_NES_REGION_NTSC;
   case 1: return BB_NES_REGION_PAL;
   case 3: return BB_NES_REGION_DENDY;
  }
  return BB_NES_REGION_AUTO;
 }
 /* Legacy iNES often has an unspecified TV flag. Read PAL only when the
  * remaining reserved bytes are clean. */
 if(data[9] == 1 && !(data[11] | data[12] | data[13] | data[14] | data[15]))
  return BB_NES_REGION_PAL;
 return BB_NES_REGION_AUTO;
}

/* Region tags contain only ASCII letters. This also keeps QuickNES's
 * loadable image independent of the C library's locale helpers. */
static inline bool bb_nes_tag_equal(const char *name, size_t len, const char *lowercase)
{
 if(len != strlen(lowercase))
  return false;
 for(size_t i = 0; i < len; i++)
  if(((unsigned char)name[i] | 0x20u) != (unsigned char)lowercase[i])
   return false;
 return true;
}

static inline bool bb_nes_pal_name(const char *name)
{
 if(!name)
  return false;
 const char *base = strrchr(name, '/');
 name = base ? base + 1 : name;
 static const char *const tags[] = {
  "europe", "australia", "pal", "germany", "france", "spain", "italy", "netherlands",
  "sweden", "e", "uk", "scandinavia", "denmark", "norway", "finland", "greece"
 };
 bool pal = false;
 for(; *name; name++) {
  if(*name != '(' && *name != '[')
   continue;
  const char *tag = name + 1;
  size_t len = 0;
  while((tag[len] >= 'A' && tag[len] <= 'Z') || (tag[len] >= 'a' && tag[len] <= 'z'))
   len++;
  if(tag[len] && tag[len] != ' ' && tag[len] != ',' && tag[len] != ')' &&
     tag[len] != ']' && tag[len] != '+')
   continue;
  if(bb_nes_tag_equal(tag,len,"usa") || bb_nes_tag_equal(tag,len,"japan") ||
     bb_nes_tag_equal(tag,len,"world"))
   return false;
  for(size_t i = 0; i < sizeof(tags) / sizeof(tags[0]); i++)
   if(bb_nes_tag_equal(tag,len,tags[i]))
    pal = true;
 }
 return pal;
}

/* The override is a launch setting. Auto uses an explicit header before the
 * cartridge's own filename, including when the cartridge is inside a ZIP. */
static inline bool bb_nes_uses_pal(enum bb_nes_region header, enum bb_nes_region override,
                                 const char *name)
{
 if(override != BB_NES_REGION_AUTO)
  return override == BB_NES_REGION_PAL;
 return header == BB_NES_REGION_PAL || (header == BB_NES_REGION_AUTO && bb_nes_pal_name(name));
}

static inline uint64_t bb_nes_rom_size(unsigned low, unsigned high, unsigned bank)
{
 if(high < 15)
  return ((high << 8) | low) * (uint64_t)bank;
 unsigned power = low >> 2;
 return power > 24 ? UINT64_MAX : (UINT64_C(1) << power) * (((low & 3) << 1) + 1);
}

static inline bool bb_nes_header_read(const uint8_t *data, size_t head_size, uint64_t file_size, bb_nes_header *out)
{
 if(!data || head_size < BB_NES_HEADER_BYTES || file_size < BB_NES_HEADER_BYTES ||
    file_size > BB_NES_MAX_FILE_BYTES || memcmp(data, "NES\032", 4))
  return false;
 bool nes20 = (data[7] & 0x0c) == 0x08;
 unsigned trainer = (data[6] & 4) ? 512u : 0;
 unsigned flags7 = !nes20 && data[15] ? 0 : data[7];   /* legacy headers may contain trailing editor signatures */
 uint64_t prg = bb_nes_rom_size(data[4], nes20 ? data[9] & 15 : 0, BB_NES_PRG_BANK_BYTES);
 uint64_t chr = bb_nes_rom_size(data[5], nes20 ? data[9] >> 4 : 0, BB_NES_CHR_BANK_BYTES);
 uint64_t room = file_size - BB_NES_HEADER_BYTES;
 if(trainer > room || !prg || prg > room - trainer || chr > room - trainer - prg)
  return false;
 if(out) {
  out->prg_bytes = (uint32_t)prg;
  out->chr_bytes = (uint32_t)chr;
  out->flags6 = data[6];
  out->flags7 = flags7;
  out->trainer_bytes = trainer;
  out->nes20 = nes20;
  out->region = bb_nes_header_region(data, nes20);
  out->mapper = (data[6] >> 4) | (flags7 & 0xf0) | (nes20 ? (data[8] & 0xf) << 8 : 0);
  out->submapper = nes20 ? data[8] >> 4 : 0;
 }
 return true;
}
/* QuickNES's mapper table and base mapping require complete PRG and CHR banks. */
static inline bool bb_nes_layout_supported(const bb_nes_header *header)
{
 return header->mapper <= 255 && header->region != BB_NES_REGION_DENDY &&
        header->prg_bytes % BB_NES_PRG_BANK_BYTES == 0 &&
        header->chr_bytes % BB_NES_CHR_BANK_BYTES == 0;
}
#endif
