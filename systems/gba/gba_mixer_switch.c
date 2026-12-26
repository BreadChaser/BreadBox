/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "gba_native_mixer.h"
#include "gba_native_mixer_signature.h"
#include <stdbool.h>
#include <stddef.h>

#ifdef BB_GBA_MIXER_ARM_HOST
#define gpsp_update_gba update_gba
#define gpsp_dynarec_enable dynarec_enable
#define gpsp_arm_update_gba_arm arm_update_gba_arm
#define gpsp_reg reg
#define gpsp_iwram iwram
#define gpsp_ewram ewram
#define gpsp_memory_map_read memory_map_read
#define gpsp_gamepak_size gamepak_size
#define gpsp_iwram_code_min iwram_code_min
#define gpsp_iwram_code_max iwram_code_max
#define gpsp_cheat_master_hook cheat_master_hook
#define gpsp_idle_loop_target_pc idle_loop_target_pc
#define gpsp_translation_gate_target_pc translation_gate_target_pc
#define gpsp_translation_gate_targets translation_gate_targets
#define WRAP(name) __wrap_##name
#define REAL(name) __real_##name
#define MIXER_TEXT
#define MIXER_COLD
#define MIXER_STATE
#define MIXER_TABLE
#else
#include "cold_code.h"
#define WRAP(name) __wrap_gpsp_##name
#define REAL(name) __real_gpsp_##name
#define MIXER_TEXT __attribute__((section(".gba_mixer_switch.text")))
#define MIXER_COLD BB_MENU_CODE __attribute__((optimize("Os")))
#define MIXER_STATE __attribute__((section(".gba_mixer_trial.bss")))
#define MIXER_TABLE __attribute__((section(".gba_native_mixer.signature")))
#endif

extern void REAL(retro_run)(void);
extern void gba_mixer_update_arm(void), gpsp_arm_update_gba_arm(void);
extern uint32_t gpsp_update_gba(int remaining);
extern unsigned gpsp_dynarec_enable;
extern uint32_t gpsp_reg[], gpsp_gamepak_size, gpsp_cheat_master_hook;
extern uint32_t gpsp_idle_loop_target_pc, gpsp_translation_gate_targets;
extern uint32_t gpsp_iwram_code_min, gpsp_iwram_code_max;
extern uint32_t gpsp_translation_gate_target_pc[];
extern uint8_t gpsp_iwram[], gpsp_ewram[], *gpsp_memory_map_read[];

enum {
    /* cpu.h REG_USERDEF + arm_emit.h armfn_gbaup_arm. The Thumb
     * and idle entries keep their existing targets for the whole session. */
    ARM_UPDATE = 32 + 2,
    PAGE_SHIFT = 10,
    SLOT_COUNT = 64,
    REWRITTEN = 0x80000000u,
};

MIXER_STATE uint32_t gba_mixer_locations[SLOT_COUNT];
static MIXER_STATE uint32_t changed_bytes[SLOT_COUNT];
static MIXER_STATE unsigned examined_low, examined_high;
static MIXER_STATE uint8_t candidate_slots[SLOT_COUNT];
static MIXER_STATE unsigned known_sites;
static MIXER_STATE uint32_t known_variants;
static MIXER_STATE bool stereo_reverb_used;
static MIXER_STATE bool armed;
static MIXER_STATE bool recheck;

#ifdef BB_GBA_MIXER_DIAGNOSTIC
MIXER_STATE unsigned gba_mixer_entries[GBA_MIXER_NONE];
MIXER_STATE unsigned gba_mixer_groups[GBA_MIXER_NONE];
MIXER_STATE unsigned gba_mixer_frames_armed;
#endif

/* The low six bits of these first opcodes are distinct. A compact table
 * rejects ordinary IWRAM words before comparing any full signature. */
static const uint32_t MIXER_TABLE first_by_tail[64] = {
    [0x10] = 0xe1d500d0, /* mono reverb */
    [0x16] = 0xe19500d6, /* stereo reverb */
    [0x03] = 0xe8950283, /* four-sample accumulation */
    [0x02] = 0xe1a065c2, /* phase-driven mixing */
    [0x22] = 0xe1a07422, /* linear halfword mix */
    [0x00] = 0xe5956000, /* packed byte accumulation */
    [0x32] = 0xe0d030f2, /* clipped halfword output */
};

/* Verified signatures also have to pay for the dispatch and batch setup. */
static inline bool may_replace(enum gba_mixer_variant variant)
{
    return variant != GBA_MIXER_NONE && variant != GBA_MIXER_reverb_four &&
           variant != GBA_MIXER_mix_halfwords_reverse;
}

static inline bool profitable_context(enum gba_mixer_variant variant)
{
    /* A sparse stereo-only call site did not recover the scheduler cost.
     * Admit this packed loop when the matching stereo mixer is also present. */
    return variant != GBA_MIXER_mix_bytes_stereo || stereo_reverb_used;
}

static inline unsigned mixer_slot(unsigned offset)
{
    return ((offset >> 2) ^ (offset >> PAGE_SHIFT)) & (SLOT_COUNT - 1);
}

static MIXER_COLD __attribute__((noinline)) void remember_mixer(unsigned word)
{
    unsigned offset = 4 * word;
    enum gba_mixer_variant variant = gba_mixer_detect(gpsp_iwram, GBA_MIXER_IWRAM + offset);
    if (!may_replace(variant))
        return;
    unsigned slot = mixer_slot(offset);
    if (!gba_mixer_locations[slot])
        candidate_slots[known_sites++] = slot;
    gba_mixer_locations[slot] = ((variant + 1) << 16) | offset;
    known_variants |= 1u << variant;
}

static inline void consider_word(unsigned i, uint32_t code)
{
    if (code == first_by_tail[code & 63])
        remember_mixer(i);
}

/* Examine only the range newly covered by the translator. Games without
 * a match keep the stock scheduler entry and do no recurring RAM sweep. */
static MIXER_COLD void discover(unsigned first, unsigned last)
{
    const uint32_t *code = (const void *)(gpsp_iwram + GBA_MIXER_IWRAM_SIZE);
    unsigned i = first;
    for (; i + 4 <= last; i += 4) {
        uint32_t a = code[i], b = code[i + 1], c = code[i + 2], d = code[i + 3];
        /* All recognized first opcodes are ARM AL, so zero-filled and
         * low-valued data spans skip the lookup altogether. */
        if ((a | b | c | d) >> 31) {
            consider_word(i, a);
            consider_word(i + 1, b);
            consider_word(i + 2, c);
            consider_word(i + 3, d);
        }
    }
    for (; i < last; ++i)
        consider_word(i, code[i]);
}

static MIXER_COLD bool candidate_is_translated(void)
{
    const uint32_t *tags = (const void *)gpsp_iwram;
    const uint8_t *code = gpsp_iwram + GBA_MIXER_IWRAM_SIZE;
    bool ready = false;
    recheck = false;
    for (unsigned i = 0; i < known_sites; ++i) {
        unsigned slot = candidate_slots[i];
        unsigned entry = gba_mixer_locations[slot];
        unsigned offset = entry & 0xffff;
        if (entry & REWRITTEN) {
            /* A mismatching byte proves the old code is still absent.
             * Reread the full body only after that byte has changed. */
            uint32_t changed = changed_bytes[slot];
            if (code[(changed >> 8) - 1] == (uint8_t)changed) {
                recheck = true;
                continue;
            }
            enum gba_mixer_variant variant = ((entry & ~REWRITTEN) >> 16) - 1;
            changed = gba_mixer_code_difference(gpsp_iwram, GBA_MIXER_IWRAM + offset, variant);
            if (changed) {
                changed_bytes[slot] = changed;
                recheck = true;
                continue;
            }
            gba_mixer_locations[slot] = entry & ~REWRITTEN;
        }
        ready |= profitable_context(((gba_mixer_locations[slot] >> 16) - 1)) &&
            tags[offset / 4] != 0;
    }
    return ready;
}

MIXER_TEXT void WRAP(retro_run)(void)
{
    unsigned first = gpsp_iwram_code_min, last = gpsp_iwram_code_max;
    if (gpsp_dynarec_enable && first <= last && last < GBA_MIXER_IWRAM_SIZE) {
        first /= 4;
        last = (last / 4) + 1;
        if (!examined_high) {
            examined_high = first;
            examined_low = first;
        }
        if (first < examined_low) {
            discover(first, examined_low);
            examined_low = first;
        }
        if (last > examined_high) {
            discover(examined_high, last);
            examined_high = last;
        }
        if (known_variants & ~(1u << GBA_MIXER_mix_bytes_stereo)) {
            if (recheck || !armed) {
                armed = candidate_is_translated();
            }
            gpsp_reg[ARM_UPDATE] = (uintptr_t)(armed ? gba_mixer_update_arm : gpsp_arm_update_gba_arm);
        }
#ifdef BB_GBA_MIXER_DIAGNOSTIC
        gba_mixer_frames_armed += armed;
#endif
    }
    REAL(retro_run)();
}

MIXER_COLD void gba_mixer_reset(void)
{
    for (unsigned i = 0; i < SLOT_COUNT; ++i)
        gba_mixer_locations[i] = 0;
    examined_low = 0;
    examined_high = 0;
    known_sites = 0;
    known_variants = 0;
    stereo_reverb_used = false;
    armed = false;
    recheck = false;
}

#ifdef BB_GBA_MIXER_ARM_HOST
void __wrap_retro_deinit(void)
{
    extern void __real_retro_deinit(void);
    gba_mixer_reset();
    __real_retro_deinit();
}
#endif

MIXER_TEXT uint32_t gba_mixer_update(int remaining)
{
    uint32_t next = gpsp_update_gba(remaining);
    unsigned offset = gpsp_reg[15] - GBA_MIXER_IWRAM;
    if (offset >= GBA_MIXER_IWRAM_SIZE || (offset & 3) || (next >> 28) ||
        gpsp_cheat_master_hook != UINT32_MAX)
        return next;

    unsigned slot = mixer_slot(offset);
    unsigned entry = gba_mixer_locations[slot];
    if (!entry || (entry & REWRITTEN) || (entry & 0xffff) != offset)
        return next;
    enum gba_mixer_variant variant = (entry >> 16) - 1;
    if (!profitable_context(variant))
        return next;
    bool rewritten = false;
    gba_mixer_memory mem = {
        .iwram = gpsp_iwram, .ewram = gpsp_ewram, .mapped = gpsp_memory_map_read,
        .rom_size = gpsp_gamepak_size, .idle_pc = gpsp_idle_loop_target_pc,
        .translation_gates = gpsp_translation_gate_target_pc,
        .translation_gate_count = gpsp_translation_gate_targets,
        .rewritten = &rewritten,
    };
    uint32_t spent = gba_mixer_run(gpsp_reg, &mem, next, variant);
    if (variant == GBA_MIXER_reverb_stereo && spent)
        stereo_reverb_used = true;
    if (rewritten) {
        changed_bytes[slot] = gba_mixer_code_difference(gpsp_iwram, gpsp_reg[15], variant);
        gba_mixer_locations[slot] |= REWRITTEN;
        armed = candidate_is_translated();
        if (!armed)
            gpsp_reg[ARM_UPDATE] = (uintptr_t)gpsp_arm_update_gba_arm;
    }
#ifdef BB_GBA_MIXER_DIAGNOSTIC
    ++gba_mixer_entries[variant];
#endif
    return next - spent;
}
