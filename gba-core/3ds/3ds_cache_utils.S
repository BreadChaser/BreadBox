/* Luma documented cache SVCs. No privileged callbacks. */
.text
.arm
.balign 4
.global ctr_clear_cache
.type ctr_clear_cache, %function
ctr_clear_cache:
    push {r4, lr}
    svc 0x92
    svc 0x94
    pop {r4, pc}

#if BB_GBA_TRIAL_ROM_SYNC
.pushsection .gba_sync_trial.text,"ax",%progbits
.global ctr_invalidate_code_cache
.type ctr_invalidate_code_cache, %function
ctr_invalidate_code_cache:
    svc 0x94
    bx lr
.size ctr_invalidate_code_cache, .-ctr_invalidate_code_cache
.popsection
#endif
.section .note.GNU-stack,"",%progbits
