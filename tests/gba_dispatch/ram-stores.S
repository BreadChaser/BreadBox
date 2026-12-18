/* Assemble the production stores, flag handling and resume dispatcher. */
#include "../../gba-core/arm/arm_stub.S"
.syntax unified
.arm

.text
.align 2
.global invoke
.type invoke,%function
invoke:
 push {r4-r12,lr}
 mov r11,r0
 mov r0,r1
 mov r1,r2
 adr r2,stores_by_mode
 ldr r2,[r2,r3,lsl #2]
 mov r3,#0xa0000000
 msr cpsr_f,r3
 adr lr,guest_pc
 bx r2
guest_pc: .word 0x03009904
.global arm_store_test_done
.type arm_store_test_done,%function
arm_store_test_done:
 mrs r0,cpsr
 pop {r4-r12,pc}
stores_by_mode:
 .word ext_store_iwram_u8,ext_store_iwram_u16,ext_store_iwram_u32
 .word ext_store_ewram_u8,ext_store_ewram_u16,ext_store_ewram_u32

.global gpsp_gba_smc_unchanged
.set gpsp_gba_smc_unchanged,gba_smc_unchanged

/* Unrelated paths must trap if the store or resume dispatcher calls them. */
.macro unexpected name
.global \name
.set \name,unexpected_path
.endm
unexpected_path:
 udf #0
unexpected check_and_raise_interrupts
unexpected execute_arm_vram
unexpected execute_spsr_restore_body
unexpected execute_store_cpsr_body
unexpected gba_journal_enabled
unexpected gba_journal_oam
unexpected gba_journal_pal
unexpected gba_journal_pending
unexpected gba_journal_vram
unexpected gba_journal_vram_range
unexpected gba_palette_generation
unexpected process_cheats
unexpected read_memory16
unexpected read_memory16s
unexpected read_memory32
unexpected read_memory8
unexpected read_memory8s
unexpected set_cpu_mode
unexpected update_gba
unexpected write_io_register16
unexpected write_io_register32
unexpected write_io_register8
unexpected write_memory16
unexpected write_memory32
unexpected write_memory8
.section .note.GNU-stack,"",%progbits
