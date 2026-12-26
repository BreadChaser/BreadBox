/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef BB_GBA_NATIVE_MIXER_H
#define BB_GBA_NATIVE_MIXER_H
#include <stdbool.h>
#include <stdint.h>

enum {
    GBA_MIXER_IWRAM = 0x03000000,
    GBA_MIXER_EWRAM = 0x02000000,
    GBA_MIXER_IWRAM_SIZE = 0x8000,
    GBA_MIXER_EWRAM_SIZE = 0x40000,
    GBA_MIXER_CPSR = 16,
    GBA_MIXER_CYCLES = 79,
    GBA_MIXER_CLIP_OFFSET = 140,
};

#define GBA_MIXER_VARIANTS(X) \
    X(reverb_four, 79) \
    X(reverb_mono, 17) \
    X(reverb_stereo, 27) \
    X(mix_four_samples, 37) \
    X(mix_halfwords, 20) \
    X(mix_halfwords_reverse, 20) \
    X(mix_halfwords_plain, 16) \
    X(clip_halfwords, 12) \
    X(mix_halfwords_first, 16) \
    X(mix_packed_words, 21) \
    X(mix_bytes_mono, 47) \
    X(mix_bytes_stereo, 72)

#define GBA_MIXER_ENUM(name, cycles) GBA_MIXER_##name,
enum gba_mixer_variant { GBA_MIXER_VARIANTS(GBA_MIXER_ENUM) GBA_MIXER_NONE };
#undef GBA_MIXER_ENUM

/* These bodies never offset the dispatch cost. The oracle can still exercise
   their archived behavior without linking them into the application. */
#ifdef BB_GBA_MIXER_REFERENCE
#define GBA_MIXER_ARCHIVED(X) X(reverb_four, 79) X(mix_halfwords_reverse, 20)
#else
#define GBA_MIXER_ARCHIVED(X)
#endif
#define GBA_MIXER_ACTIVE(X) \
    X(reverb_mono, 17) X(reverb_stereo, 27) X(mix_four_samples, 37) \
    X(mix_halfwords, 20) X(mix_halfwords_plain, 16) X(clip_halfwords, 12) \
    X(mix_halfwords_first, 16) X(mix_packed_words, 21) \
    X(mix_bytes_mono, 47) X(mix_bytes_stereo, 72) GBA_MIXER_ARCHIVED(X)

typedef struct {
    uint8_t *iwram, *ewram;
    uint8_t *const *mapped;
    uint32_t rom_size, code_start, code_size;
    uint32_t idle_pc;
    const uint32_t *translation_gates;
    unsigned translation_gate_count;
    bool *rewritten;
} gba_mixer_memory;

enum gba_mixer_variant gba_mixer_detect(const uint8_t *iwram, uint32_t pc);
uint32_t gba_mixer_code_difference(const uint8_t *iwram, uint32_t pc, enum gba_mixer_variant variant);
uint32_t gba_mixer_run(uint32_t reg[19], const gba_mixer_memory *mem, uint32_t budget,
                       enum gba_mixer_variant variant);
void gba_mixer_reset(void);
#ifndef __3DS__
/* Host conformance tests use the same recognition and execution entry points. */
uint32_t gba_native_mixer(uint32_t reg[19], uint8_t *iwram, uint8_t *ewram, uint32_t budget);
#endif

#endif
