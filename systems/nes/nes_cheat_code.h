/* QuickNES cheat syntax shared by the core and the pause menu. GPL-2.0-or-later. */
#ifndef BB_NES_CHEAT_CODE_H
#define BB_NES_CHEAT_CODE_H
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include "nes_header.h"

enum {
 BB_NES_CHEAT_SLOTS = 20, BB_NES_CHEAT_PARTS = 64,
 BB_NES_GAME_GENIE_MEMORY_KIB = 48
};
typedef struct {
 unsigned address, value;
 char genie[9];
} bb_nes_cheat_code;

/* BBCH attachment key, independent of the player's payload-CRC .cht name. */
static inline void bb_nes_cheat_key(uint8_t key[16], uint32_t crc, const bb_nes_header *header)
{
 const uint32_t words[] = {crc, header->prg_bytes, header->chr_bytes,
                         (header->mapper << 16) | (header->submapper << 8) | !!header->trainer_bytes};
 for(unsigned i = 0; i < 4; ++i)
  for(unsigned b = 0; b < 4; ++b)
   key[4 * i + b] = (uint8_t)(words[i] >> (24 - 8 * b));
}

static inline int bb_nes_cheat_hex(char c)
{
 if(c >= '0' && c <= '9') return c - '0';
 if(c >= 'a' && c <= 'f') return c - 'a' + 10;
 if(c >= 'A' && c <= 'F') return c - 'A' + 10;
 return -1;
}

/* Each part is one six/eight-letter Game Genie code or an exact AAAA:VV RAM write. */
static inline bool bb_nes_cheat_part(const char *text, size_t size, bb_nes_cheat_code *code)
{
 while(size && *text == ' ') { text++; size--; }
 while(size && text[size - 1] == ' ') size--;
 if(size == 7 && text[4] == ':') {
  unsigned hex = 0;
  for(unsigned i = 0; i < 7; i++) {
   if(i == 4) continue;
   int digit = bb_nes_cheat_hex(text[i]);
   if(digit < 0) return false;
   hex = (hex << 4) | (unsigned)digit;
  }
  unsigned address = hex >> 8;
  if(address >= 0x2000) return false;
  if(code) { code->address = address; code->value = hex & 0xff; code->genie[0] = 0; }
  return true;
 }
 if(size != 6 && size != 8) return false;
 static const char alphabet[] = "APZLGITYEOXUKSVN";
 for(size_t i = 0; i < size; i++) {
  char c = text[i];
  if(c >= 'a' && c <= 'z') c -= 'a' - 'A';
  const char *letter = strchr(alphabet, c);
  /* Eight letters require the compare flag in the third character. */
  if(!letter || (size == 8 && i == 2 && letter < alphabet + 8)) return false;
 }
 if(code) { memcpy(code->genie, text, size); code->genie[size] = 0; }
 return true;
}

/* No partial application: one bad part rejects the full code. */
static inline unsigned bb_nes_cheat_parse(const char *text, bb_nes_cheat_code *codes)
{
 if(!text || strlen(text) >= 1024) return 0;
 for(unsigned i = 0; i < BB_NES_CHEAT_PARTS; i++) {
  const char *next = strchr(text, '+');
  size_t size = next ? (size_t)(next - text) : strlen(text);
  if(!bb_nes_cheat_part(text, size, codes ? &codes[i] : NULL)) return 0;
  if(!next) return i + 1;
  text = next + 1;
 }
 return 0;
}
#endif
