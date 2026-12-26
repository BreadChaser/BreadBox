/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "gba_native_mixer.h"
#include "gba_native_mixer_signature.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define WORD(value) value,
#define DECLARE(name, cycles) \
    extern unsigned oracle_##name(uint32_t *); \
    static const uint32_t code_##name[] = {GBA_MIXER_CODE_##name(WORD)};
GBA_MIXER_VARIANTS(DECLARE)
static const uint32_t code_reverb_clip[] = {GBA_MIXER_CODE_reverb_clip(WORD)};
#undef DECLARE
#undef WORD
extern uint32_t oracle_reverb_marker;

static const struct {
    unsigned (*execute)(uint32_t *);
    const uint32_t *code;
    size_t size;
    unsigned cycles;
    const char *name;
} variants[] = {
#define VARIANT(name, cycles) {oracle_##name, code_##name, sizeof(code_##name), cycles, #name},
    GBA_MIXER_VARIANTS(VARIANT)
#undef VARIANT
};

enum { WINDOW = 1536, INPUT = 1024, OUTPUT = 4096, GOOD_FLAGS = 0x2000001f };
static _Alignas(4) uint8_t iwram[GBA_MIXER_IWRAM_SIZE * 2], ewram[GBA_MIXER_EWRAM_SIZE * 2];
static _Alignas(4) uint8_t guest_input[WINDOW], guest_output[WINDOW * 3];
static uint32_t random_state = 12345;

static uint32_t random_word(void)
{
    random_state ^= random_state << 13;
    random_state ^= random_state >> 17;
    random_state ^= random_state << 5;
    return random_state;
}

static unsigned clip_cycles(const uint8_t *input)
{
    unsigned additional = 0;
    for (unsigned sample = 0; sample < 4; ++sample) {
        uint32_t v;
        memcpy(&v, input + 4*sample, sizeof(v));
        if ((v ^ (v << 1)) & 0x8000)
            additional += 3;
        if ((v ^ (v << 1)) & 0x80000000)
            additional += 4;
    }
    return additional ? 37 + additional : 0;
}

static void vector(unsigned variant, unsigned n)
{
    const uint32_t wpc = 4 * (0x1800 + (n & 127));
    uint8_t *input = iwram + GBA_MIXER_IWRAM_SIZE + INPUT;
    uint8_t *out = ewram + OUTPUT;
    memcpy(iwram + GBA_MIXER_IWRAM_SIZE + wpc, variants[variant].code, variants[variant].size);
    uint8_t *clip_code = iwram + GBA_MIXER_IWRAM_SIZE + wpc - GBA_MIXER_CLIP_OFFSET;
    const int reverb = variant == GBA_MIXER_reverb_four;
    if (reverb) {
        memcpy(clip_code, code_reverb_clip, sizeof(code_reverb_clip));
        memset(clip_code + sizeof(code_reverb_clip), 0, 4);
        oracle_reverb_marker = 0;
    }
    unsigned count = 1 + random_word() % 40;
    int clipped = reverb && n % 13 == 0;
    for (unsigned i = 0; i < WINDOW; i += 4) {
        uint32_t w = random_word();
        if (reverb && !clipped)
            w = (w & ~0x40004000u) | ((w >> 1) & 0x40004000u);
        memcpy(input + i, &w, 4);
    }
    if (clipped) {
        uint32_t clip = n & 1 ? 0x40008000 : 0x80004000;
        memcpy(input, &clip, sizeof(clip));
    }
    for (unsigned i = 0; i < sizeof(guest_output); i += 4) {
        uint32_t w = random_word();
        memcpy(out + i, &w, 4);
    }
    memcpy(guest_input, input, WINDOW);
    memcpy(guest_output, out, sizeof(guest_output));
    uint32_t regs[19], arm[19];
    for (unsigned i = 0; i < 19; ++i)
        regs[i] = random_word();
    regs[15] = GBA_MIXER_IWRAM + wpc;
    regs[16] = GOOD_FLAGS;
    memcpy(arm, regs, sizeof(regs));
    uint32_t vin=GBA_MIXER_IWRAM+INPUT, vout=GBA_MIXER_EWRAM+OUTPUT;
    uint32_t hin=(uintptr_t)guest_input, hout=(uintptr_t)guest_output;
    unsigned in_reg=0, out_reg=5, count_reg=4, decrement=1;
    unsigned history_reg=19, history=WINDOW;
    switch (variant) {
    case GBA_MIXER_reverb_four:
        regs[14] = arm[14] = 0x80008000;
        count_reg = 9;
        decrement = 4;
        break;
    case GBA_MIXER_reverb_mono:
    case GBA_MIXER_reverb_stereo:
        in_reg = 19;
        history_reg = 7;
        regs[6] = arm[6] = 64;
        break;
    case GBA_MIXER_mix_four_samples:
        in_reg = 3;
        count_reg = 14;
        break;
    case GBA_MIXER_mix_halfwords:
    case GBA_MIXER_mix_halfwords_reverse:
    case GBA_MIXER_mix_halfwords_first:
    case GBA_MIXER_mix_packed_words: {
        out_reg = 1;
        count_reg = 19;
        unsigned step = 1 + (random_word() & 2047);
        unsigned reverse = variant == GBA_MIXER_mix_halfwords_reverse;
        regs[2] = arm[2] = reverse ? 0x20000 : 0;
        regs[4] = arm[4] = 256;
        regs[5] = arm[5] = 0;
        regs[8] = arm[8] = step;
        unsigned advance = variant == GBA_MIXER_mix_packed_words ? step * 2 : step;
        arm[3] = reverse ? arm[2] - count * advance : count * advance;
        regs[3] = reverse ? arm[3] - advance : arm[3] + advance;
        if (!reverse)
            regs[16] = arm[16] = 0x8000001f;
        break;
    }
    case GBA_MIXER_mix_halfwords_plain:
        in_reg = 1;
        out_reg = 0;
        regs[2] = arm[2] = 0;
        regs[3] = arm[3] = random_word() & 255;
        break;
    case GBA_MIXER_mix_bytes_mono:
    case GBA_MIXER_mix_bytes_stereo:
        in_reg = 3;
        count_reg = 8;
        decrement = 4;
        break;
    case GBA_MIXER_clip_halfwords:
        out_reg = 1;
        count_reg = 2;
        regs[4] = arm[4] = -128;
        break;
    }
    if (in_reg < 19)
        regs[in_reg] = vin;
    regs[out_reg]=vout;
    if (in_reg < 19)
        arm[in_reg] = hin;
    arm[out_reg]=hout;
    if (history_reg < 19) {
        regs[history_reg] = vout + history;
        arm[history_reg] = hout + history;
    }
    if (count_reg < 19) {
        arm[count_reg] = count * decrement;
        regs[count_reg] = (count + 1) * decrement;
    }
    enum gba_mixer_variant match = gba_mixer_detect(iwram, regs[15]);
    assert(match == variant);
    gba_mixer_memory mem = {.iwram=iwram, .ewram=ewram};
    unsigned cycles = variants[variant].cycles;
    uint32_t gate = regs[15] + 4;
    if (variant == GBA_MIXER_mix_four_samples && n & 1) {
        cycles = 32;
        mem.translation_gates = &gate;
        mem.translation_gate_count = 1;
    }
    uint32_t charge = count * cycles;
    if (clipped) {
        for (unsigned i = 0; i < count; ++i)
            charge += clip_cycles(input + 16*i);
        clip_code[0] ^= 1;
        assert(gba_mixer_run(regs, &mem, charge + 1, match) == 0);
        clip_code[0] ^= 1;
    }
    uint32_t spent = gba_mixer_run(regs, &mem, charge + 1, match);
    unsigned exit = variants[variant].execute(arm);
    if (reverb) {
        uint32_t marker;
        memcpy(&marker, clip_code + sizeof(code_reverb_clip), sizeof(marker));
        assert(marker == oracle_reverb_marker);
    }
    assert(exit == 0 && spent == charge);
    assert((arm[16] >> 28) == 6); /* exact SUBS/CMP ending at zero */
    if (in_reg < 19)
        arm[in_reg] = arm[in_reg] - hin + vin;
    arm[out_reg] = arm[out_reg] - hout + vout;
    if (history_reg < 19)
        arm[history_reg] = arm[history_reg] - hout + vout;
    if (count_reg < 19)
        arm[count_reg] += decrement;
    else
        arm[3] = regs[3];
    if (memcmp(arm, regs, 15 * sizeof(uint32_t))) {
        for (unsigned i = 0; i < 15; ++i)
            if (arm[i] != regs[i])
                fprintf(stderr, "%s r%u guest=%08x native=%08x\n", variants[variant].name, i, arm[i], regs[i]);
        assert(0);
    }
    assert(!memcmp(input, guest_input, WINDOW));
    assert(!memcmp(out, guest_output, sizeof(guest_output)));
}

int main(void)
{
    long page_size = sysconf(_SC_PAGESIZE);
    assert(page_size > 0);
    uintptr_t page = (uintptr_t)&oracle_reverb_marker & ~(uintptr_t)(page_size - 1);
    assert(!mprotect((void *)page, page_size, PROT_READ | PROT_WRITE | PROT_EXEC));
    for (unsigned variant = 0; variant < GBA_MIXER_NONE; ++variant) {
        for (unsigned i = 0; i < 12500; ++i)
            vector(variant, i);
        printf("%s: 12,500 real ARM instruction comparisons passed\n", variants[variant].name);
    }
}
