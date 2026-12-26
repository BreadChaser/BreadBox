/* SPDX-License-Identifier: GPL-2.0-or-later */
#include "gba_native_mixer_signature.h"
#define W(value) .word value ;

.syntax unified
.text
.arm

.macro entry name, target
.global oracle_\name
.type oracle_\name, %function
oracle_\name:
    push {r4-r11, lr}
    push {r0}
    ldr r1, [r0, #64]
    msr cpsr_f, r1
    ldr lr, [r0, #56]
    ldm r0, {r0-r12}
    b \target
.endm

.macro finish status
    push {lr}
    ldr lr, [sp, #4]
    stm lr, {r0-r12}
    pop {r0}
    str r0, [lr, #56]
    mrs r0, cpsr
    str r0, [lr, #64]
    add sp, sp, #4
    mov r0, #\status
    pop {r4-r11, pc}
.endm

entry reverb_four, 1f
2:  GBA_MIXER_CODE_reverb_clip(W)
.global oracle_reverb_marker
oracle_reverb_marker:
    .word 0
    .space 140 - (. - 2b)
1:  GBA_MIXER_CODE_reverb_four(W)
    finish 0

entry reverb_mono, 1f
1:  GBA_MIXER_CODE_reverb_mono(W)
    finish 0

entry reverb_stereo, 1f
1:  GBA_MIXER_CODE_reverb_stereo(W)
    finish 0

entry mix_four_samples, 1f
1:  GBA_MIXER_CODE_mix_four_samples(W)
    finish 0

entry mix_halfwords, 1f
1:  GBA_MIXER_CODE_mix_halfwords(W)
    finish 0

entry mix_halfwords_reverse, 1f
1:  GBA_MIXER_CODE_mix_halfwords_reverse(W)
    finish 0

entry mix_halfwords_plain, 1f
1:  GBA_MIXER_CODE_mix_halfwords_plain(W)
    finish 0

entry clip_halfwords, 1f
1:  GBA_MIXER_CODE_clip_halfwords(W)
    finish 0

entry mix_halfwords_first, 1f
1:  GBA_MIXER_CODE_mix_halfwords_first(W)
    finish 0

entry mix_packed_words, 1f
1:  GBA_MIXER_CODE_mix_packed_words(W)
    finish 0

entry mix_bytes_mono, 1f
1:  GBA_MIXER_CODE_mix_bytes_mono(W)
    finish 0

entry mix_bytes_stereo, 1f
1:  GBA_MIXER_CODE_mix_bytes_stereo(W)
    finish 0

.section .note.GNU-stack,"",%progbits
