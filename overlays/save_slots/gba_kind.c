#include "../../app/save_convert/gba_kind.h"
#include <string.h>

/* gba_over.h is the core's initializer. Keep its schema and flags here so the
 * import code can use it without linking any of the core. The host suite pins
 * the corresponding gpSP policy and tests against load_gamepak itself. */
typedef struct {
    char gamepak_code[5];
    uint16_t flags;
    uint32_t idle_loop_target_pc;
    uint32_t translation_gate_target_1;
    uint32_t translation_gate_target_2;
    uint32_t translation_gate_target_3;
} ini_t;

#define FLAGS_FLASH_128KB 0x0100
#define FLAGS_RUMBLE      0x0200
#define FLAGS_RTC         0x0400
#define FLAGS_EEPROM      0x0800
#define FLAGS_SERIAL      0x8000
#define FLAGS_GBA_PLAYER  0x0000
#define FLAGS_RFU         0x0001
#define FLAGS_SERIAL_POKE 0x0002
#define FLAGS_SERIAL_AW1  0x0003
#define FLAGS_SERIAL_AW2  0x0004
#include "../../gba-core/gba_over.h"

enum {
    ROM_PAGE = 32 * 1024,
    ROM_BLOCK = 1024 * 1024,
    ROM_MIN_CACHE = 4 * ROM_BLOCK,
    ROM_MAX = 32 * ROM_BLOCK,
    SIG_OVERLAP = sizeof("FLASH512_V") - 2
};

enum {
    SIG_FLASH64  = 1 << 0,
    SIG_FLASH128 = 1 << 1,
    SIG_SRAM     = 1 << 2,
    SIG_EEPROM   = 1 << 3
};

typedef struct {
    bb_gba_kind_reader read;
    void *arg;
    unsigned char *scratch;
    size_t capacity;
    unsigned *whole;
} rom_reader;

static bool starts_with(const unsigned char *p, size_t left, const char *tag, size_t len)
{
    return left >= len && !memcmp(p, tag, len);
}

static unsigned signature(const unsigned char *p, size_t left)
{
    switch (*p) {
    case 'E':
        if (starts_with(p, left, "EEPROM_V", 8)) return SIG_EEPROM;
        break;
    case 'S':
        if (starts_with(p, left, "SRAM_V", 6)) return SIG_SRAM;
        break;
    case 'F':
        if (starts_with(p, left, "FLASH1M_V", 9)) return SIG_FLASH128;
        if (starts_with(p, left, "FLASH512_V", 10) || starts_with(p, left, "FLASH_V", 7))
            return SIG_FLASH64;
        break;
    }
    return 0;
}

static bool scan_block(const rom_reader *rom, size_t start, size_t end, size_t rounded,
                       unsigned char *header, unsigned *found)
{
    const bool primary = header != NULL;
    /* ZIP input cannot rewind. Collect import evidence on the same reads,
     * carrying split tags even across gpSP's independent cache blocks. */
    size_t carry = rom->whole && start ? SIG_OVERLAP : 0;
    for (size_t pos = start; pos < end;) {
        const size_t space = rom->capacity - carry;
        const size_t take = end - pos < space ? end - pos : space;
        if (!rom->read(rom->arg, pos, rom->scratch + carry, take))
            return false;
        if (primary && pos == 0)
            memcpy(header, rom->scratch, BB_GBA_KIND_MIN_SCRATCH);
        const size_t base = pos - carry;
        const size_t count = carry + take;
        pos += take;
        carry = pos < end ? SIG_OVERLAP : 0;
        size_t starts = count - carry;
        if (!primary) {
            /* gpSP's fallback considers aligned starts before the last ten
             * bytes of each rounded cache block. Padding is all 0xFF. */
            const size_t limit = rounded - 10;
            const size_t eligible = base < limit ? limit - base : 0;
            if (starts > eligible)
                starts = eligible;
        }
        const size_t stride = primary || rom->whole ? 1 : 4;
        const size_t stop = rom->whole ? count - carry : starts;
        for (size_t i = (stride - base % stride) % stride; i < stop; i += stride) {
            const unsigned char *p = rom->scratch + i;
            unsigned tag = signature(p, count - i);
            if (primary || (base + i >= start && i < starts && (base + i) % 4 == 0))
                *found |= tag;
            if (rom->whole) {
                if (*p == 'S' && starts_with(p, count - i, "SRAM_F_V", 8))
                    tag = SIG_SRAM;
                *rom->whole |= tag;
            }
        }
        if (rom->whole && pos == end && end == start + ROM_BLOCK)
            carry = SIG_OVERLAP;
        if (carry)
            memmove(rom->scratch, rom->scratch + count - carry, carry);
    }
    return true;
}

static unsigned preferred_tag(unsigned found)
{
    if (found & SIG_EEPROM) return SIG_EEPROM;
    if (found & SIG_SRAM) return SIG_SRAM;
    if (found & SIG_FLASH128) return SIG_FLASH128;
    return found & SIG_FLASH64;
}

static bool code_is_eligible(const unsigned char *code)
{
    for (size_t i = 0; i < 4; i++)
        if ((code[i] >= 'A' && code[i] <= 'Z') || (code[i] >= '0' && code[i] <= '9'))
            return true;
    return false;
}

static bool pokemon_family(const unsigned char *header)
{
    const unsigned char *code = header + 0xac;
    return !memcmp(header + 0xa0, "POKEMON", 7) ||
           !memcmp(code, "AXV", 3) || !memcmp(code, "AXP", 3) ||
           !memcmp(code, "BPE", 3) || !memcmp(code, "BPR", 3) || !memcmp(code, "BPG", 3);
}

static bool original_pokemon_title(const unsigned char *title)
{
    return !memcmp(title, "POKEMON FIRE", 12) || !memcmp(title, "POKEMON LEAF", 12) ||
           !memcmp(title, "POKEMON EMER", 12) || !memcmp(title, "POKEMON RUBY", 12) ||
           !memcmp(title, "POKEMON SAPP", 12);
}

static unsigned scan_fallback(const rom_reader *rom, size_t bytes, size_t rounded)
{
    unsigned found = 0, guaranteed = 0;
    bool unstable = false;
    /* A missing primary match also excludes matches in fallback block zero. */
    for (size_t start = ROM_BLOCK; start < bytes; start += ROM_BLOCK) {
        const size_t next = start + ROM_BLOCK;
        const size_t end = bytes < next ? bytes : next;
        const size_t padded_end = rounded < next ? rounded : next;
        if (!scan_block(rom, start, end, padded_end, NULL, &found)) {
            if (rom->whole) *rom->whole = 0;  /* Never use partial evidence. */
            return 0;
        }
        const unsigned best = preferred_tag(found);
        if (best == SIG_EEPROM)
            unstable = true;  /* gpSP may replace a fallback-only EEPROM guess at runtime. */
        if (next >= ROM_MIN_CACHE || next >= bytes) {
            if (start >= ROM_MIN_CACHE && best != guaranteed)
                unstable = true;
            guaranteed = best;
            if (!guaranteed)
                unstable = true;
        }
        if (unstable && !rom->whole) return 0;
    }
    return unstable ? 0 : guaranteed;
}

static bb_gba_kind detect(const unsigned char game_code[4], size_t rom_bytes,
                              bb_gba_kind_reader read, void *arg,
                              void *scratch, size_t scratch_bytes, unsigned *whole)
{
    const bb_gba_kind unknown = {0};
    if (!game_code || !read || !scratch || scratch_bytes < BB_GBA_KIND_MIN_SCRATCH ||
        rom_bytes < BB_GBA_KIND_MIN_SCRATCH || rom_bytes > ROM_MAX)
        return unknown;

    const rom_reader rom = {read, arg, scratch, scratch_bytes, whole};
    unsigned char supplied_code[4], header[BB_GBA_KIND_MIN_SCRATCH];
    memcpy(supplied_code, game_code, sizeof(supplied_code));
    const size_t rounded = (rom_bytes + ROM_PAGE - 1) & ~(size_t)(ROM_PAGE - 1);
    const size_t first = rom_bytes < ROM_BLOCK ? rom_bytes : ROM_BLOCK;
    unsigned found = 0;
    if (!scan_block(&rom, 0, first, 0, header, &found) ||
        memcmp(supplied_code, header + 0xac, sizeof(supplied_code)))
        return unknown;

    char code[5] = "UNKN";
    if (code_is_eligible(supplied_code))
        memcpy(code, supplied_code, sizeof(supplied_code));
    bool known = false;
    unsigned flags = 0;
    for (size_t i = 0; i < sizeof(gbaover) / sizeof(gbaover[0]); i++) {
        if (!strcmp(code, gbaover[i].gamepak_code)) {
            known = true;
            flags |= gbaover[i].flags;
        }
    }

    const bool pokemon = pokemon_family(header);
    unsigned selected = flags & FLAGS_EEPROM ? SIG_EEPROM : preferred_tag(found);
    if (!selected)
        selected = pokemon ? SIG_FLASH128 : scan_fallback(&rom, rom_bytes, rounded);
    const bool inferred = !selected;
    if (inferred) {
        /* Without a cached FLASH1M_V the core may report a 64 KiB chip ID. */
        if (!whole || !*whole || *whole == SIG_FLASH128 || (*whole & (*whole - 1))) return unknown;
        selected = *whole;
    }

    bool flash128 = (flags & FLAGS_FLASH_128KB) != 0;
    if (selected == SIG_FLASH128) flash128 = true;
    if (selected == SIG_FLASH64) flash128 = false;
    bool rtc = (flags & FLAGS_RTC) || !memcmp(code, "U3I", 3) ||
               !memcmp(code, "U32", 3) || !memcmp(code, "U33", 3);
    const bool engine = pokemon || (selected == SIG_FLASH128);
    const bool hack = header[3] != 0xea || header[0xb2] != 0x96 || !known ||
                      (pokemon && !original_pokemon_title(header + 0xa0)) ||
                      (engine && rounded > 16 * ROM_BLOCK);
    if (engine && hack)
        return (bb_gba_kind){BB_GBA_KIND_FLASH, {128 * 1024, 0}, true};
    rtc = rtc || (pokemon && flash128);
    if (selected == SIG_EEPROM)
        return (bb_gba_kind){BB_GBA_KIND_EEPROM, {512, 8192}, rtc};
    if (selected == SIG_SRAM)
        return (bb_gba_kind){BB_GBA_KIND_SRAM, {32 * 1024, 0}, rtc};
    return (bb_gba_kind){BB_GBA_KIND_FLASH, {flash128 ? 128 * 1024 : 64 * 1024, 0}, rtc};
}

bb_gba_kind bb_gba_kind_detect(const unsigned char game_code[4], size_t rom_bytes,
                              bb_gba_kind_reader read, void *arg,
                              void *scratch, size_t scratch_bytes)
{
    return detect(game_code, rom_bytes, read, arg, scratch, scratch_bytes, NULL);
}

bb_gba_kind bb_gba_kind_import(const unsigned char game_code[4], size_t rom_bytes,
                              bb_gba_kind_reader read, void *arg,
                              void *scratch, size_t scratch_bytes)
{
    unsigned whole = 0;
    return detect(game_code, rom_bytes, read, arg, scratch, scratch_bytes, &whole);
}
