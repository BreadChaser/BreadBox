/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "gba_native_mixer.h"
#include "gba_native_mixer_signature.h"

#include <assert.h>
#include <string.h>

#define WORD(value) value,
static const uint32_t mono[] = {GBA_MIXER_CODE_reverb_mono(WORD)};
static const uint32_t packed_stereo[] = {GBA_MIXER_CODE_mix_bytes_stereo(WORD)};
#undef WORD

enum { CANDIDATE = 0x2640, ARM_UPDATE = 34 };
_Alignas(4) uint8_t iwram[2 * GBA_MIXER_IWRAM_SIZE], ewram[2 * GBA_MIXER_EWRAM_SIZE];
uint8_t *memory_map_read[1];
uint32_t reg[64], gamepak_size, cheat_master_hook = UINT32_MAX;
uint32_t idle_loop_target_pc, translation_gate_targets, translation_gate_target_pc[1];
uint32_t iwram_code_min = UINT32_MAX, iwram_code_max;
unsigned dynarec_enable = 1;
void arm_update_gba_arm(void) {}
void gba_mixer_update_arm(void) {}
void __real_retro_run(void) {}
void __real_retro_deinit(void) {}
uint32_t update_gba(int cycles)
{
    assert(cycles == 0);
    return 100;
}
extern void __wrap_retro_run(void), __wrap_retro_deinit(void);
extern uint32_t gba_mixer_update(int);
extern uint32_t gba_mixer_locations[64];

static void initialize_registers(void)
{
    reg[3] = 32;
    reg[4] = 16;
    reg[5] = GBA_MIXER_EWRAM;
    reg[7] = GBA_MIXER_EWRAM + 1024;
    reg[15] = GBA_MIXER_IWRAM + CANDIDATE;
    reg[16] = 0x2000001f;
    memset(ewram, 4, 1024);
}

int main(void)
{
    uint32_t stock = (uint32_t)(uintptr_t)arm_update_gba_arm;
    uint32_t hooked = (uint32_t)(uintptr_t)gba_mixer_update_arm;
    reg[ARM_UPDATE] = stock;
    for (unsigned i = 0; i < 120; ++i)
        __wrap_retro_run();
    assert(reg[ARM_UPDATE] == stock);

    uint8_t *body = iwram + GBA_MIXER_IWRAM_SIZE + CANDIDATE;
    memcpy(body, mono, sizeof(mono));
    iwram_code_min = 0x2500;
    iwram_code_max = 0x2700;
    __wrap_retro_run();
    assert(reg[ARM_UPDATE] == stock);
    iwram[CANDIDATE] = 1;
    __wrap_retro_run();
    assert(reg[ARM_UPDATE] == hooked);
    initialize_registers();
    assert(gba_mixer_update(0) < 100 && reg[4] < 16);

    initialize_registers();
    body[12] ^= 1;
    assert(gba_mixer_update(0) == 100 && reg[4] == 16);
    assert(reg[ARM_UPDATE] == stock);
    __wrap_retro_run();
    assert(reg[ARM_UPDATE] == stock);
    body[16] ^= 1;
    body[12] ^= 1;
    __wrap_retro_run();
    assert(reg[ARM_UPDATE] == stock);
    body[16] ^= 1;
    __wrap_retro_run();
    assert(reg[ARM_UPDATE] == hooked);
    assert(gba_mixer_update(0) < 100 && reg[4] < 16);

    __wrap_retro_deinit();
    __wrap_retro_run();
    assert(reg[ARM_UPDATE] == hooked);
    initialize_registers();
    assert(gba_mixer_update(0) < 100 && reg[4] < 16);

    /* The packed stereo span alone does not pay for arming the scheduler. */
    __wrap_retro_deinit();
    memcpy(body, packed_stereo, sizeof(packed_stereo));
    reg[ARM_UPDATE] = stock;
    __wrap_retro_run();
    assert(reg[ARM_UPDATE] == stock);
    return 0;
}
