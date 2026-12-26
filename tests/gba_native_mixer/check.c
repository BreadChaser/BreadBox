/* SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../../systems/gba/gba_native_mixer.h"

#include "../../systems/gba/gba_native_mixer_signature.h"

#define WORD(value) value,
static const uint32_t mixer_code[] = {GBA_MIXER_CODE_reverb_four(WORD)};
#undef WORD

enum { GBA_MIXER_PC = GBA_MIXER_IWRAM + 0x3100, INPUT = 0x1400, LEFT = 0x2600, RIGHT = LEFT + 0x630,
       CODE = GBA_MIXER_PC - GBA_MIXER_IWRAM };
static uint8_t iwram[GBA_MIXER_IWRAM_SIZE * 2];
static uint8_t ewram[GBA_MIXER_EWRAM_SIZE * 2];
static uint8_t before_iwram[sizeof(iwram)];
static uint8_t before_ewram[sizeof(ewram)];
static uint8_t *const ram = iwram + GBA_MIXER_IWRAM_SIZE;
static uint32_t reg[19];

static void set_word(uint8_t *bytes, unsigned address, uint32_t word)
{
    memcpy(bytes + address, &word, sizeof(word));
}

static uint32_t word(const uint8_t *bytes, unsigned address)
{
    uint32_t value;
    memcpy(&value, bytes + address, sizeof(value));
    return value;
}

static void set_up(void)
{
    memset(reg, 0, sizeof(reg));
    memset(iwram, 0, sizeof(iwram));
    memset(ewram, 0, sizeof(ewram));
    memcpy(ram + CODE, mixer_code, sizeof(mixer_code));
    reg[0] = GBA_MIXER_IWRAM + INPUT;
    reg[5] = GBA_MIXER_EWRAM + LEFT;
    reg[8] = 0xff00ff00;
    reg[9] = 12;
    reg[10] = 0x80000000;
    reg[14] = 0x80008000;
    reg[15] = GBA_MIXER_PC;
    reg[GBA_MIXER_CPSR] = 0x2000001f;
    set_word(ram, INPUT, 0x11200abc);
    set_word(ram, INPUT + 4, 0x1200f1f1);
    set_word(ram, INPUT + 8, 0x2333c0c0);
    set_word(ram, INPUT + 12, 0xe0001100);
    set_word(ewram, LEFT, 0x33aa11bb);
    set_word(ewram, RIGHT, 0xc700cc44);
}

static void reject_without_running(uint32_t budget)
{
    uint32_t old_regs[19];
    memcpy(old_regs, reg, sizeof(reg));
    memcpy(before_iwram, iwram, sizeof(iwram));
    memcpy(before_ewram, ewram, sizeof(ewram));
    assert(gba_native_mixer(reg, iwram, ewram, budget) == 0);
    assert(memcmp(reg, old_regs, sizeof(reg)) == 0);
    assert(memcmp(iwram, before_iwram, sizeof(iwram)) == 0);
    assert(memcmp(ewram, before_ewram, sizeof(ewram)) == 0);
}

int main(void)
{
    set_up();
    reject_without_running(GBA_MIXER_CYCLES);
    reg[GBA_MIXER_CPSR] |= 0x20;
    reject_without_running(200);

    set_up();
    ewram[GBA_MIXER_EWRAM_SIZE + LEFT + 2] = 1;
    reject_without_running(200);

    set_up();
    reg[5] = reg[0];
    reject_without_running(200);

    set_up();
    reg[0] = GBA_MIXER_PC;
    reject_without_running(200);

    set_up();
    set_word(ram, INPUT, 0x40000000);
    reject_without_running(200);

    set_up();
    for (size_t offset = 0; offset < sizeof(mixer_code); ++offset) {
        ram[CODE + offset] ^= 1;
        reject_without_running(200);
        ram[CODE + offset] ^= 1;
    }
    assert(gba_native_mixer(reg, iwram, ewram, 80) == GBA_MIXER_CYCLES);
    assert(reg[0] == GBA_MIXER_IWRAM + INPUT + 16);
    assert(reg[5] == GBA_MIXER_EWRAM + LEFT + 4);
    assert(reg[9] == 8 && reg[15] == GBA_MIXER_PC);
    assert(reg[GBA_MIXER_CPSR] == 0x2000001f);
    assert(word(ram, INPUT) == 0xfbd60b47);
    assert(word(ram, INPUT + 4) == 0x06b6f62c);
    assert(word(ram, INPUT + 8) == 0xfe35f071);
    assert(word(ram, INPUT + 12) == 0xfe9cfd48);
    assert(word(ewram, LEFT) == 0x2281e315);
    assert(word(ewram, RIGHT) == 0xc0462422);
    assert(reg[11] == 0xbb33aa11 && reg[12] == 0x44c700cc);

    ram[CODE + 16] ^= 1;
    reject_without_running(200);
    puts("Verified mixer budget, tagged buffers and immediate rewrite fallback");
}
