/* SNES Game Genie and Pro Action Replay input. GPL-2.0-or-later. */
#ifndef BB_SNES_CHEATS_H
#define BB_SNES_CHEATS_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { BB_SNES_CHEATS_ON = 32, BB_SNES_CHEAT_PARTS = 8, BB_SNES_CHEAT_BYTES = 128 };

typedef struct {
    uint32_t addr;
    uint8_t value;
    bool substitute;
} bb_snes_cheat_part;

static inline int bb_snes_cheat_hex(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static inline bool bb_snes_cheat_decode(const char *code, size_t length, bool gg, bb_snes_cheat_part *part)
{
    const unsigned separator = gg ? 4 : 6;
    if (length != 9 && (gg || length != 8))
        return false;
    if (length == 9 && code[separator] != ' ' &&
        (gg ? code[separator] != '-' && code[separator] != '_' : code[separator] != ':' && code[separator] != ';'))
        return false;
    static const uint8_t gg_digits[16] = {4, 6, 13, 14, 2, 7, 8, 3, 11, 5, 12, 9, 10, 0, 15, 1};
    uint32_t word = 0;
    for (unsigned i = 0; i < 8; ++i) {
        const int digit = bb_snes_cheat_hex(code[i + (length == 9 && i >= separator)]);
        if (digit < 0)
            return false;
        word = (word << 4) | (uint32_t)(gg ? gg_digits[digit] : digit);
    }
    if (gg) {
        static const uint8_t address_bits[24] = {
            6, 7, 8, 9, 16, 17, 18, 19, 14, 15, 0, 1, 20, 21, 22, 23, 2, 3, 4, 5, 10, 11, 12, 13,
        };
        part->addr = 0;
        for (unsigned i = 0; i < 24; ++i)
            part->addr |= ((word >> address_bits[i]) & 1) << i;
        part->value = word >> 24;
    } else {
        part->addr = word >> 8;
        part->value = word & 0xff;
    }
    part->substitute = gg;
    return true;
}

static inline bool bb_snes_cheat_wram(uint32_t addr)
{
    const unsigned bank = addr >> 16;
    return bank == 0x7e || bank == 0x7f || ((bank & 0x7f) <= 0x3f && (addr & 0xffff) < 0x2000);
}

/* The returned count is zero if any part is malformed or unsupported. */
static inline unsigned bb_snes_cheat_parse(const char *code, bb_snes_cheat_part parts[BB_SNES_CHEAT_PARTS])
{
    if (!code)
        return 0;
    size_t length = 0;
    while (length <= BB_SNES_CHEAT_BYTES && code[length])
        ++length;
    if (length > BB_SNES_CHEAT_BYTES)
        return 0;

    const char *end = code + length;
    unsigned count = 0;
    for (const char *start = code; count < BB_SNES_CHEAT_PARTS;) {
        const char *next = start;
        while (next != end && *next != '+')
            ++next;
        while (start != next && (*start == ' ' || *start == '\t'))
            ++start;
        const char *last = next;
        while (last != start && (last[-1] == ' ' || last[-1] == '\t'))
            --last;
        bb_snes_cheat_part *part = &parts[count++];
        if (!bb_snes_cheat_decode(start, (size_t)(last - start), true, part) &&
            (!bb_snes_cheat_decode(start, (size_t)(last - start), false, part) || !bb_snes_cheat_wram(part->addr)))
            return 0;
        if (next == end)
            return count;
        start = next + 1;
    }
    return 0;
}
#endif
