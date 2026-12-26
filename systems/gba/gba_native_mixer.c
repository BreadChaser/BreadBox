/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "gba_native_mixer.h"

#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#if defined(__3DS__)
#include "cold_code.h"
#define MIXER_HOT __attribute__((section(".gba_native_mixer.text")))
#define MIXER_CHANNEL __attribute__((section(".gba_mixer_channels.text"), noinline))
#define MIXER_COLD BB_MENU_CODE __attribute__((optimize("Os")))
#define MIXER_SIGNATURE __attribute__((section(".gba_native_mixer.signature")))
#else
#define MIXER_HOT
#define MIXER_CHANNEL
#define MIXER_COLD
#define MIXER_SIGNATURE
#endif

#include "gba_native_mixer_signature.h"

#define WORD(value) value,
#define BODY(name, cycles) static const uint32_t code_##name[] MIXER_SIGNATURE = {GBA_MIXER_CODE_##name(WORD)};
GBA_MIXER_ACTIVE(BODY)
#ifdef BB_GBA_MIXER_REFERENCE
static const uint32_t code_reverb_clip[] MIXER_SIGNATURE = {GBA_MIXER_CODE_reverb_clip(WORD)};
#endif
#undef BODY
#undef WORD

typedef struct {
    const uint32_t *code;
    uint16_t size, cycles;
} mixer_signature;

#define SIGNATURE(name, cycles) [GBA_MIXER_##name] = {code_##name, sizeof(code_##name), cycles},
static const mixer_signature signatures[GBA_MIXER_NONE] MIXER_SIGNATURE = {GBA_MIXER_ACTIVE(SIGNATURE)};
#undef SIGNATURE

typedef uint32_t mixer_word __attribute__((may_alias));
typedef int16_t mixer_half __attribute__((may_alias));

enum { STEREO_STRIDE = 0x630, NZCV = 0xf0000000u, TAKEN_SUBS = 0x20000000u };

static inline uint32_t load_word(const uint8_t *bytes)
{
    uint32_t word;
    memcpy(&word, bytes, sizeof(word));
    return word;
}

static inline void store_word(uint8_t *bytes, uint32_t word)
{
    memcpy(bytes, &word, sizeof(word));
}

static inline uint32_t rotate(uint32_t value, unsigned n)
{
    return value >> n | value << (32 - n);
}

static inline uint32_t shifted(uint32_t value, unsigned n)
{
    return (uint32_t)((int32_t)value >> n);
}

static inline bool overlaps(unsigned a, unsigned size_a, unsigned b, unsigned size_b)
{
    return a < b + size_b && b < a + size_a;
}

static inline bool data_only(const uint8_t *tags, unsigned offset, unsigned size)
{
    for (unsigned word = 0; word < size; word += 4)
        if (load_word(tags + offset + word))
            return false;
    return true;
}

#ifdef BB_GBA_MIXER_REFERENCE
static bool timing_override_in(const gba_mixer_memory *mem, uint32_t start, unsigned size)
{
    if (mem->idle_pc - start < size)
        return true;
    for (unsigned i = 0; i < mem->translation_gate_count; ++i)
        if (mem->translation_gates[i] - start < size)
            return true;
    return false;
}

static inline uint32_t feedback(uint32_t sum, uint32_t history)
{
    uint32_t value = shifted(sum, 18) + shifted(history, 19);
    return value + ((value >> 31) * 40);
}

/* Verify the side path and its guest scratch word once when a batch first
 * needs saturation. The input span is also written by the output filter. */
static mixer_word *clip_scratch(const gba_mixer_memory *mem,
                                          unsigned source, unsigned length, uint32_t mask)
{
    unsigned loop = mem->code_start - GBA_MIXER_IWRAM;
    if (mask != 0x80008000 || loop < GBA_MIXER_CLIP_OFFSET)
        return NULL;
    unsigned helper = loop - GBA_MIXER_CLIP_OFFSET;
    unsigned scratch = helper + sizeof(code_reverb_clip);
    uint8_t *ram = mem->iwram + GBA_MIXER_IWRAM_SIZE;
    if (overlaps(source, length, helper, GBA_MIXER_CLIP_OFFSET) ||
        !data_only(mem->iwram, scratch, 4) ||
        timing_override_in(mem, GBA_MIXER_IWRAM + helper, GBA_MIXER_CLIP_OFFSET) ||
        memcmp(ram + helper, code_reverb_clip, sizeof(code_reverb_clip)))
        return NULL;
    return (mixer_word *)(ram + scratch);
}

static inline uint32_t saturate(uint32_t value, unsigned *charge)
{
    uint32_t overflow = (value ^ (value << 1)) & 0x80008000u;
    if (overflow & 0x8000) {
        value = ((value & ~0x3fc0u) | 0x4000) - ((value & 0x4000) >> 8);
        *charge += 3;
    }
    if (overflow >> 31) {
        value = ((value & ~0x3fc00000u) | 0x40000000) - ((value & 0x40000000) >> 8);
        *charge += 4;
    }
    return value;
}

static inline uint32_t feedback_pair(uint32_t value, uint32_t left, uint32_t right)
{
    return feedback(rotate(value, 16), right) + (feedback(value, left) << 16);
}

/* All intermediates wrap like the original ARM words. */
static unsigned reverb_four(uint32_t *r, const gba_mixer_memory *mem,
                                      unsigned budget, unsigned *passes)
{
    if (r[9] <= 4 || r[9] > 352)
        return 0;
    unsigned count = (r[9] - 1) / 4, by_budget = (budget - 1) / GBA_MIXER_CYCLES;
    unsigned n = count < by_budget ? count : by_budget;
    if (!n)
        return 0;
    unsigned source = r[0] - GBA_MIXER_IWRAM, output = r[5] - GBA_MIXER_EWRAM;
    unsigned length = 16 * n;
    if (((source | output) & 3) || source > GBA_MIXER_IWRAM_SIZE - length ||
        output > GBA_MIXER_EWRAM_SIZE - STEREO_STRIDE - 4 * n)
        return 0;
    const unsigned right = output + STEREO_STRIDE;
    const uint8_t *tags = mem->ewram + GBA_MIXER_EWRAM_SIZE;
    if (overlaps(source, length, mem->code_start - GBA_MIXER_IWRAM, mem->code_size) ||
        !data_only(mem->iwram, source, length) ||
        !data_only(tags, output, 4 * n) || !data_only(tags, right, 4 * n))
        return 0;

    mixer_word *in = (mixer_word *)(mem->iwram + GBA_MIXER_IWRAM_SIZE + source);
    mixer_word *left = (mixer_word *)(mem->ewram + output);
    mixer_word *other = (mixer_word *)(mem->ewram + right);
    mixer_word *scratch = NULL;
    uint32_t mask = r[8], lane = shifted(r[10], 15), clip = r[14];
    uint32_t old_left = 0, old_right = 0, left_feedback = 0, right_feedback = 0;
    unsigned i = 0, spent = 0;
    for (; i < n && budget - spent > GBA_MIXER_CYCLES; ++i) {
        uint32_t a = in[0], b = in[1], c = in[2], d = in[3];
        uint32_t check = ((a ^ (a << 1)) | (b ^ (b << 1)) |
                          (c ^ (c << 1)) | (d ^ (d << 1))) & clip;
        unsigned charge = GBA_MIXER_CYCLES;
        if (check) {
            if (!scratch)
                scratch = clip_scratch(mem, source, length, clip);
            if (!scratch)
                break;
            charge += 37;
            a = saturate(a, &charge);
            b = saturate(b, &charge);
            c = saturate(c, &charge);
            d = saturate(d, &charge);
            if (budget - spent <= charge)
                break;
            *scratch = clip;
        }
        spent += charge;
        uint32_t odd = ((rotate(a, 15) & mask) >> 8) | (rotate(b, 15) & mask);
        uint32_t even = ((rotate(c, 15) & mask) >> 8) | (rotate(d, 15) & mask);
        old_right = *other;
        *other++ = (odd & ~lane) | (even << 16);
        old_left = *left;
        *left++ = (even & lane) | (odd >> 16);

        in[3] = feedback_pair(d, old_left, old_right);
        in[1] = feedback_pair(b, rotate(old_left, 16), rotate(old_right, 16));
        in[2] = feedback_pair(c, rotate(old_left, 24), rotate(old_right, 24));
        old_left = rotate(old_left, 8);
        old_right = rotate(old_right, 8);
        left_feedback = feedback(a, old_left);
        right_feedback = feedback(rotate(a, 16), old_right);
        in[0] = right_feedback + (left_feedback << 16);
        in += 4;
    }
    if (!i)
        return 0;
    r[0] += 16 * i;
    r[1] = in[-4];
    r[2] = in[-3];
    r[3] = in[-2];
    r[4] = in[-1];
    r[5] += 4 * i;
    r[6] = left_feedback;
    r[7] = right_feedback;
    r[9] -= 4 * i;
    r[11] = old_left;
    r[12] = old_right;
    *passes = i;
    return spent;
}
#endif

/* Canonical RAM and resident cartridge pages only. Preserve the GP bus for
 * mirrors, unaligned transfers, unloaded pages and writes to translated code. */
static MIXER_HOT uint8_t *mixer_ram(const gba_mixer_memory *mem, uint32_t addr,
                                   unsigned count, bool write, unsigned align)
{
    unsigned off = addr - GBA_MIXER_IWRAM;
    if (!count || count > GBA_MIXER_EWRAM_SIZE || (addr & (align - 1)))
        return NULL;
    if (count <= GBA_MIXER_IWRAM_SIZE && off <= GBA_MIXER_IWRAM_SIZE - count) {
        if (!write || (!overlaps(addr, count, mem->code_start, mem->code_size) &&
                       data_only(mem->iwram, off & ~3u, ((off & 3) + count + 3) & ~3u)))
            return mem->iwram + GBA_MIXER_IWRAM_SIZE + off;
        return NULL;
    }
    off = addr - GBA_MIXER_EWRAM;
    if (off <= GBA_MIXER_EWRAM_SIZE - count &&
        (!write || data_only(mem->ewram + GBA_MIXER_EWRAM_SIZE, off & ~3u,
                             ((off & 3) + count + 3) & ~3u)))
        return mem->ewram + off;
    return NULL;
}

static MIXER_HOT uint8_t *mixer_sample(const gba_mixer_memory *mem, uint32_t addr,
                                      unsigned count, unsigned align)
{
    if (mem->mapped && addr >= 0x08000000 && addr < 0x0d000000 &&
        !(addr & (align - 1)) && (addr & 0x1ffffff) + count <= mem->rom_size &&
        (addr & 0x7fff) + count <= 0x8000) {
        uint8_t *page = mem->mapped[addr >> 15];
        return page ? page + (addr & 0x7fff) : NULL;
    }
    return mixer_ram(mem, addr, count, false, align);
}

static inline uint32_t signed_byte(uint8_t value)
{
    return (uint32_t)(int32_t)(int8_t)value;
}

static inline unsigned limit(unsigned a, unsigned b)
{
    return a < b ? a : b;
}

static MIXER_HOT unsigned reverb_bytes(uint32_t *r, const gba_mixer_memory *mem,
                                       unsigned budget, bool stereo)
{
    if ((int32_t)r[4] <= 1)
        return 0;
    unsigned charge = stereo ? 27 : 17;
    unsigned n = limit(r[4] - 1, stereo ? (budget - 1) / 27 : (budget - 1) / 17);
    if (!n)
        return 0;
    int8_t *out = (int8_t *)mixer_ram(mem, r[5], n, true, 1);
    const int8_t *prev = (const int8_t *)mixer_ram(mem, r[7], n, false, 1);
    if (!out || !prev)
        return 0;
    uint32_t mul = r[3], product = 0, value = 0;
    if (stereo) {
        int8_t *right = (int8_t *)mixer_ram(mem, r[5] + r[6], n, true, 1);
        const int8_t *history = (const int8_t *)mixer_ram(mem, r[7] + r[6], n, false, 1);
        if (!right || !history)
            return 0;
        for (unsigned i = 0; i < n; ++i) {
            product = (*out + *prev++ + *right + *history++) * mul;
            value = shifted(product, 9);
            value += (value >> 7) & 1;
            *right++ = value;
            *out++ = value;
        }
    } else {
        for (unsigned i = 0; i < n; ++i) {
            product = (*out + *prev++) * mul;
            value = shifted(product, 8);
            value += (value >> 7) & 1;
            *out++ = value;
        }
    }
    r[0] = value;
    r[1] = product;
    r[4] -= n;
    r[5] += n;
    r[7] += n;
    return n * charge;
}

static MIXER_HOT unsigned mix_four_samples(uint32_t *r, const gba_mixer_memory *mem,
                                            unsigned budget, unsigned charge)
{
    if ((int32_t)r[14] <= 1)
        return 0;
    unsigned n = limit(r[14] - 1, charge == 32 ? (budget - 1) / 32 : (budget - 1) / 37);
    if (!n)
        return 0;
    mixer_word *out = (mixer_word *)mixer_ram(mem, r[5], n * 16, true, 4);
    const mixer_word *sample = (const mixer_word *)mixer_sample(mem, r[3], n * 4, 4);
    if (!out || !sample)
        return 0;
    uint32_t word = r[10], gain = r[11], a = 0, b = 0, c = 0, d = 0, last = 0;
    for (unsigned i = 0; i < n; ++i) {
        a = out[0] + signed_byte(word) * gain;
        b = out[1] + signed_byte(word >> 8) * gain;
        c = out[2] + signed_byte(word >> 16) * gain;
        last = signed_byte(word >> 24);
        d = out[3] + last * gain;
        word = *sample++;
        out[0] = a;
        out[1] = b;
        out[2] = c;
        out[3] = d;
        out += 4;
    }
    r[0] = a;
    r[1] = b;
    r[6] = last;
    r[7] = c;
    r[9] = d;
    r[10] = word;
    r[3] += n * 4;
    r[5] += n * 16;
    r[14] -= n;
    return n * charge;
}

static MIXER_HOT unsigned mix_bytes(uint32_t *r, const gba_mixer_memory *mem,
                                    unsigned budget, bool stereo)
{
    if ((int32_t)r[8] <= 4 || r[5] >= 0x40000000)
        return 0;
    unsigned n = limit((r[8] - 1) / 4, stereo ? (budget - 1) / 72 : (budget - 1) / 47);
    if (!n)
        return 0;
    const int8_t *sample = (const int8_t *)mixer_sample(mem, r[3], 4 * n, 1);
    mixer_word *out = (mixer_word *)mixer_ram(mem, r[5], 4 * n, true, 4);
    mixer_word *right = stereo ? (mixer_word *)mixer_ram(mem, r[5] + STEREO_STRIDE, 4 * n, true, 4) : NULL;
    if (!sample || !out || (stereo && (!right || n * 4 > STEREO_STRIDE)))
        return 0;
    uint32_t left_gain = r[10], right_gain = r[11];
    uint32_t a = 0, b = 0, input = 0, product = 0;
    for (unsigned i = 0; i < n; ++i) {
        a = out[i];
        if (stereo)
            b = right[i];
        for (unsigned j = 0; j < 4; ++j) {
            input = (int32_t)*sample++;
            product = input * left_gain & ~0xff0000u;
            a = product + rotate(a, 8);
            if (stereo) {
                product = input * right_gain & ~0xff0000u;
                b = product + rotate(b, 8);
            }
        }
        if (stereo)
            right[i] = b;
        out[i] = a;
    }
    r[0] = input;
    r[1] = product;
    r[3] += 4 * n;
    r[5] += 4 * n;
    r[6] = a;
    if (stereo)
        r[7] = b;
    r[8] -= 4 * n;
    return n * (stereo ? 72 : 47);
}

static inline uint32_t compare_flags(uint32_t a, uint32_t b)
{
    uint32_t d = a - b;
    return (d & 0x80000000u) | ((uint32_t)(d == 0) << 30) |
        ((uint32_t)(a >= b) << 29) | (((a ^ b) & (a ^ d)) >> 3 & 0x10000000u);
}

/* A single resident span covers all samples in a monotone phase interval. */
static MIXER_HOT const int8_t *phase_samples(const gba_mixer_memory *mem, uint32_t base,
                                           int32_t start, int32_t end, unsigned fraction)
{
    int32_t first = (start < end ? start : end) >> fraction;
    int32_t last = (start < end ? end : start) >> fraction;
    uint32_t addr = base + (uint32_t)first;
    const uint8_t *span = mixer_sample(mem, addr, (unsigned)(last - first) + 1, 1);
    return span ? (const int8_t *)span + ((start >> fraction) - first) : NULL;
}

static MIXER_CHANNEL unsigned mix_phase(uint32_t *r, const gba_mixer_memory *mem,
                                   unsigned budget, enum gba_mixer_variant kind)
{
#ifdef BB_GBA_MIXER_REFERENCE
    bool reverse = kind == GBA_MIXER_mix_halfwords_reverse;
#else
    const bool reverse = false;
#endif
    bool initial = kind == GBA_MIXER_mix_halfwords_first;
    bool packed = kind == GBA_MIXER_mix_packed_words;
    unsigned bytes = packed ? 4 : 2, charge = initial ? 16 : packed ? 21 : 20;
    if (r[4] > INT32_MAX || r[5] >= r[4] || r[8] > (unsigned)(INT32_MAX >> packed))
        return 0;
    unsigned time = initial ? (budget - 1) / 16 : packed ? (budget - 1) / 21 : (budget - 1) / 20;
    unsigned n = limit(time, (r[4] - r[5] - 1) >> (packed ? 2 : 1));
    if (!n)
        return 0;
    int32_t phase = r[2], stop = r[3];
    int32_t step = reverse ? -(int32_t)r[8] : (int32_t)(r[8] << packed);
    int64_t last = (int64_t)phase + (int64_t)n * step;
    if (last > INT32_MAX || last < INT32_MIN)
        return 0;
    if (step && (reverse ? last <= stop : last >= stop)) {
        int64_t distance = reverse ? (int64_t)phase - stop : (int64_t)stop - phase;
        if (distance <= 0)
            return 0;
        n = (uint32_t)(distance - 1) / (r[8] << packed);
        if (!n)
            return 0;
        last = (int64_t)phase + (int64_t)n * step;
    }
    if (reverse ? last <= stop : last >= stop)
        return 0;

    const int8_t *sample = phase_samples(mem, r[0], phase, (int32_t)last - step, 11);
    uint8_t *out = mixer_ram(mem, r[1] + r[5], n * bytes, true, bytes);
    if (!sample || !out)
        return 0;
    int first = phase >> 11;
    uint32_t gain = r[7], accumulator = r[9], mixed = 0;
    if (packed) {
        mixer_word *dest = (mixer_word *)out;
        for (unsigned i = 0; i < n; ++i) {
            mixed = shifted(gain * sample[(phase >> 11) - first], 8) << 16;
            mixed |= mixed >> 16;
            accumulator = dest[i] + mixed;
            dest[i] = accumulator;
            phase += step;
        }
    } else if (initial) {
        mixer_half *dest = (mixer_half *)out;
        for (unsigned i = 0; i < n; ++i) {
            mixed = shifted(gain * sample[(phase >> 11) - first], 8);
            dest[i] = mixed;
            phase += step;
        }
    } else {
        mixer_half *dest = (mixer_half *)out;
        for (unsigned i = 0; i < n; ++i) {
            accumulator = dest[i];
            mixed = accumulator + shifted(gain * sample[(phase >> 11) - first], 8);
            dest[i] = mixed;
            phase += step;
        }
    }
    r[2] = phase;
    r[5] += bytes * n;
    r[6] = mixed;
    r[9] = accumulator;
    uint32_t flags = packed ? compare_flags(r[5], r[4]) : compare_flags(phase, r[3]);
    r[16] = (r[16] & ~NZCV) | flags;
    return n * charge;
}

static inline bool phase_variant(enum gba_mixer_variant kind)
{
    return kind == GBA_MIXER_mix_halfwords ||
#ifdef BB_GBA_MIXER_REFERENCE
           kind == GBA_MIXER_mix_halfwords_reverse ||
#endif
           kind == GBA_MIXER_mix_halfwords_first || kind == GBA_MIXER_mix_packed_words;
}

static MIXER_HOT unsigned mix_halfwords_plain(uint32_t *r, const gba_mixer_memory *mem,
                                              unsigned budget)
{
    if ((int32_t)r[4] <= 1)
        return 0;
    unsigned n = limit(r[4] - 1, (budget - 1) / 16);
    if (!n)
        return 0;
    uint32_t phase = r[2], step = r[3];
    uint64_t last = phase + (uint64_t)(n - 1) * step;
    if (last > UINT32_MAX)
        return 0;
    uint32_t first = phase >> 8, end = last >> 8;
    const int8_t *sample = (const int8_t *)mixer_sample(mem, r[1] + first, end - first + 1, 1);
    mixer_half *out = (mixer_half *)mixer_ram(mem, r[0], 2 * n, true, 2);
    if (!sample || !out)
        return 0;
    uint32_t gain = r[5], product = 0, mixed = 0;
    for (unsigned i = 0; i < n; ++i) {
        product = gain * sample[(phase >> 8) - first];
        mixed = out[i] + product;
        out[i] = mixed;
        phase += step;
    }
    r[0] += 2 * n;
    r[2] = phase;
    r[4] -= n;
    r[7] = mixed;
    r[8] = product;
    return n * 16;
}

static MIXER_HOT unsigned clip_halfwords(uint32_t *r, const gba_mixer_memory *mem,
                                         unsigned budget)
{
    if ((int32_t)r[2] <= 1)
        return 0;
    unsigned n = limit(r[2] - 1, (budget - 1) / 12);
    if (!n)
        return 0;
    const mixer_half *sample = (const mixer_half *)mixer_ram(mem, r[0], 2 * n, false, 2);
    uint8_t *out = mixer_ram(mem, r[1], n, true, 1);
    if (!sample || !out)
        return 0;
    int32_t floor = r[4], value = 0;
    for (unsigned i = 0; i < n; ++i) {
        value = sample[i] >> 6;
        if (value > 127)
            value = 127;
        if (value < floor)
            value = floor;
        out[i] = value;
    }
    r[0] += 2 * n;
    r[1] += n;
    r[2] -= n;
    r[3] = value;
    return n * 12;
}

MIXER_COLD enum gba_mixer_variant gba_mixer_detect(const uint8_t *iwram, uint32_t pc)
{
    unsigned offset = pc - GBA_MIXER_IWRAM;
    if (offset >= GBA_MIXER_IWRAM_SIZE || (offset & 3))
        return GBA_MIXER_NONE;
    const uint8_t *words = iwram + GBA_MIXER_IWRAM_SIZE + offset;
    uint32_t first = load_word(words);
    for (unsigned i = 0; i < GBA_MIXER_NONE; ++i) {
        const mixer_signature *sig = &signatures[i];
        if (sig->size && first == *sig->code && offset <= (unsigned)GBA_MIXER_IWRAM_SIZE - sig->size &&
            memcmp(words, sig->code, sig->size) == 0)
            return i;
    }
    return GBA_MIXER_NONE;
}

MIXER_COLD uint32_t gba_mixer_code_difference(const uint8_t *iwram, uint32_t pc,
                                            enum gba_mixer_variant variant)
{
    unsigned offset = pc - GBA_MIXER_IWRAM;
    const mixer_signature *sig = &signatures[variant];
    const uint8_t *code = iwram + GBA_MIXER_IWRAM_SIZE + offset;
    const uint8_t *expected = (const void *)sig->code;
    for (unsigned i = 0; i < sig->size; ++i)
        if (code[i] != expected[i])
            return ((offset + i + 1) << 8) | code[i];
    return 0;
}

MIXER_HOT uint32_t gba_mixer_run(uint32_t reg[19], const gba_mixer_memory *mem, uint32_t budget,
                                enum gba_mixer_variant variant)
{
    if (!budget || budget > 8192 || variant >= GBA_MIXER_NONE || (reg[16] & 0x20) ||
        (!phase_variant(variant) && (reg[16] & NZCV) != TAKEN_SUBS))
        return 0;

    /* Signature bytes are revalidated at the scheduler boundary, before
     * every batch. RAM does not change concurrently during a batch. */
    unsigned offset = reg[15] - GBA_MIXER_IWRAM;
    const mixer_signature *sig = &signatures[variant];
    if (!sig->size || offset > (unsigned)GBA_MIXER_IWRAM_SIZE - sig->size)
        return 0;
    if (memcmp(mem->iwram + GBA_MIXER_IWRAM_SIZE + offset, sig->code, sig->size)) {
        if (mem->rewritten)
            *mem->rewritten = true;
        return 0;
    }

    gba_mixer_memory guarded = *mem;
    guarded.code_start = reg[15];
    guarded.code_size = sig->size;
    if (mem->idle_pc - reg[15] < sig->size)
        return 0;
    unsigned charge = sig->cycles;
    for (unsigned i = 0; i < mem->translation_gate_count; ++i) {
        uint32_t delta = mem->translation_gates[i] - reg[15];
        if (delta >= sig->size)
            continue;
        /* The emitter's forced block split after Golf's LDM leaves its
         * five pending cycles uncharged. Other splits are unqualified. */
        if (variant != GBA_MIXER_mix_four_samples || delta != 4)
            return 0;
        charge = 32;
    }
    uint32_t spent = 0;
    unsigned passes = 0;
    switch (variant) {
#ifdef BB_GBA_MIXER_REFERENCE
    case GBA_MIXER_reverb_four: spent = reverb_four(reg, &guarded, budget, &passes); break;
#else
    case GBA_MIXER_reverb_four:
    case GBA_MIXER_mix_halfwords_reverse:
        break;
#endif
    case GBA_MIXER_reverb_mono: spent = reverb_bytes(reg, &guarded, budget, false); break;
    case GBA_MIXER_reverb_stereo: spent = reverb_bytes(reg, &guarded, budget, true); break;
    case GBA_MIXER_mix_four_samples: spent = mix_four_samples(reg, &guarded, budget, charge); break;
    case GBA_MIXER_mix_halfwords:
#ifdef BB_GBA_MIXER_REFERENCE
    case GBA_MIXER_mix_halfwords_reverse:
#endif
    case GBA_MIXER_mix_halfwords_first:
    case GBA_MIXER_mix_packed_words:
        spent = mix_phase(reg, &guarded, budget, variant);
        break;
    case GBA_MIXER_mix_halfwords_plain: spent = mix_halfwords_plain(reg, &guarded, budget); break;
    case GBA_MIXER_clip_halfwords: spent = clip_halfwords(reg, &guarded, budget); break;
    case GBA_MIXER_mix_bytes_mono: spent = mix_bytes(reg, &guarded, budget, false); break;
    case GBA_MIXER_mix_bytes_stereo: spent = mix_bytes(reg, &guarded, budget, true); break;
    case GBA_MIXER_NONE: break;
    }
#ifdef BB_GBA_MIXER_DIAGNOSTIC
    extern unsigned gba_mixer_groups[];
    if (variant != GBA_MIXER_reverb_four)
        passes = spent / charge;
    gba_mixer_groups[variant] += passes;
#else
    (void)passes;
#endif
    return spent;
}

#ifndef __3DS__
uint32_t gba_native_mixer(uint32_t reg[19], uint8_t *iwram, uint8_t *ewram,
                          uint32_t budget)
{
    gba_mixer_memory mem = {.iwram = iwram, .ewram = ewram};
    return gba_mixer_run(reg, &mem, budget, gba_mixer_detect(iwram, reg[15]));
}
#endif
