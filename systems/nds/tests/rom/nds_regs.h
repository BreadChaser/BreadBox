/* Bare-metal register definitions and shared mailbox for the NDS M3 test ROM. CC0-1.0. */
#ifndef NDS_TEST_REGS_H
#define NDS_TEST_REGS_H
#include <stdint.h>

#define REG8(a)  (*(volatile uint8_t *)(uintptr_t)(a))
#define REG16(a) (*(volatile uint16_t *)(uintptr_t)(a))
#define REG32(a) (*(volatile uint32_t *)(uintptr_t)(a))

#define REG_DISPCNT_A  REG32(0x04000000)
#define REG_DISPSTAT   REG16(0x04000004)
#define REG_VCOUNT     REG16(0x04000006)
#define REG_BG0CNT_A   REG16(0x04000008)
#define REG_BG1CNT_A   REG16(0x0400000A)
#define REG_BG0HOFS_A  REG16(0x04000010)
#define REG_BG0VOFS_A  REG16(0x04000012)
#define REG_BG1HOFS_A  REG16(0x04000014)
#define REG_BG1VOFS_A  REG16(0x04000016)
#define REG_MBRIGHT_A  REG16(0x0400006C)

#define REG_DISPCNT_B  REG32(0x04001000)
#define REG_BG0CNT_B   REG16(0x04001008)
#define REG_BG2CNT_B   REG16(0x0400100C)
#define REG_BG2PA_B    REG16(0x04001020)
#define REG_BG2PB_B    REG16(0x04001022)
#define REG_BG2PC_B    REG16(0x04001024)
#define REG_BG2PD_B    REG16(0x04001026)
#define REG_BG2X_B     REG32(0x04001028)
#define REG_BG2Y_B     REG32(0x0400102C)
#define REG_MBRIGHT_B  REG16(0x0400106C)

#define REG_DMA0SAD    REG32(0x040000B0)
#define REG_DMA0DAD    REG32(0x040000B4)
#define REG_DMA0CNT    REG32(0x040000B8)
#define REG_DMA1SAD    REG32(0x040000BC)
#define REG_DMA1DAD    REG32(0x040000C0)
#define REG_DMA1CNT    REG32(0x040000C4)
#define REG_DMA0FILL   REG32(0x040000E0)

#define REG_TM0CNT_L   REG16(0x04000100)
#define REG_TM0CNT_H   REG16(0x04000102)
#define REG_TM1CNT_L   REG16(0x04000104)
#define REG_TM1CNT_H   REG16(0x04000106)

#define REG_KEYINPUT   REG16(0x04000130)
#define REG_EXTKEYIN   REG16(0x04000136)
#define REG_IPCSYNC    REG16(0x04000180)
#define REG_IPCFIFOCNT REG16(0x04000184)
#define REG_IPCFIFOSND REG32(0x04000188)
#define REG_IPCFIFORCV REG32(0x04100000)

#define REG_AUXSPICNT  REG16(0x040001A0)
#define REG_ROMCTRL    REG32(0x040001A4)
#define REG_GAMECMD    ((volatile uint8_t *)(uintptr_t)0x040001A8)
#define REG_CARDDATA   REG32(0x04100010)

#define REG_SPICNT     REG16(0x040001C0)
#define REG_SPIDATA    REG8(0x040001C2)

#define REG_IME        REG32(0x04000208)
#define REG_IE         REG32(0x04000210)
#define REG_IF         REG32(0x04000214)

#define REG_VRAMCNT_A  REG8(0x04000240)
#define REG_VRAMCNT_B  REG8(0x04000241)
#define REG_VRAMCNT_C  REG8(0x04000242)
#define REG_VRAMCNT_D  REG8(0x04000243)
#define REG_WRAMCNT    REG8(0x04000247)

#define REG_DIVCNT     REG16(0x04000280)
#define REG_DIV_NUM_L  REG32(0x04000290)
#define REG_DIV_NUM_H  REG32(0x04000294)
#define REG_DIV_DEN_L  REG32(0x04000298)
#define REG_DIV_RES_L  REG32(0x040002A0)
#define REG_DIV_REM_L  REG32(0x040002A8)
#define REG_SQRTCNT    REG16(0x040002B0)
#define REG_SQRT_RES   REG32(0x040002B4)
#define REG_SQRT_PAR_L REG32(0x040002B8)
#define REG_SQRT_PAR_H REG32(0x040002BC)
#define REG_POWCNT1    REG16(0x04000304)

#define IRQ_VBLANK   (1u << 0)
#define IRQ_HBLANK   (1u << 1)
#define IRQ_VCOUNT   (1u << 2)
#define IRQ_TIMER0   (1u << 3)
#define IRQ_DMA0     (1u << 8)
#define IRQ_IPCSYNC  (1u << 16)
#define IRQ_IPCRECV  (1u << 18)

/* Shared status block in Main RAM (0x02200000) for ARM7<->ARM9 and host test inspection. */
typedef struct {
	volatile uint32_t arm7_pass;       /* 1 when ARM7 self-tests all passed */
	volatile uint32_t arm7_vblanks;
	volatile uint32_t arm7_keys_ext;   /* low 16: EXTKEYIN, high 16: touch_x | (touch_y << 8) */
	volatile uint32_t arm9_pass_mask;  /* bits 0..11: all 12 M3 tests (0xFFF = all pass) */
	volatile uint32_t arm9_vblanks;
	volatile uint32_t arm9_done;       /* 0xBEEF0003 once initial test pass completes */
	volatile uint32_t touch_xy;        /* (touch_down << 16) | (touch_y << 8) | touch_x */
	volatile uint32_t keys_held;       /* active-high pressed buttons (bits 0..11) */
} nds_test_mailbox;

#define MAILBOX ((nds_test_mailbox *)(uintptr_t)0x02200000)

static inline void swi_vblank_wait(void) { __asm__ volatile("swi 0x050000" ::: "r0", "r1", "r2", "r3", "memory"); }
static inline uint32_t swi_sqrt(uint32_t n)
{
	register uint32_t r0 __asm__("r0") = n;
	__asm__ volatile("swi 0x0D0000" : "+r"(r0) :: "r1", "r2", "r3");
	return r0;
}
static inline int32_t swi_div(int32_t num, int32_t den, int32_t *rem_out)
{
	register int32_t r0 __asm__("r0") = num;
	register int32_t r1 __asm__("r1") = den;
	__asm__ volatile("swi 0x090000" : "+r"(r0), "+r"(r1) :: "r2", "r3");
	if (rem_out) *rem_out = r1;
	return r0;
}
static inline void swi_cpuset(const void *src, void *dst, uint32_t mode)
{
	register uint32_t r0 __asm__("r0") = (uint32_t)(uintptr_t)src;
	register uint32_t r1 __asm__("r1") = (uint32_t)(uintptr_t)dst;
	register uint32_t r2 __asm__("r2") = mode;
	__asm__ volatile("swi 0x0B0000" : "+r"(r0), "+r"(r1), "+r"(r2) :: "r3", "memory");
}
static inline void swi_cpufastset(const void *src, void *dst, uint32_t mode)
{
	register uint32_t r0 __asm__("r0") = (uint32_t)(uintptr_t)src;
	register uint32_t r1 __asm__("r1") = (uint32_t)(uintptr_t)dst;
	register uint32_t r2 __asm__("r2") = mode;
	__asm__ volatile("swi 0x0C0000" : "+r"(r0), "+r"(r1), "+r"(r2) :: "r3", "memory");
}
static inline uint16_t swi_crc16(uint16_t init, const void *addr, uint32_t len)
{
	register uint32_t r0 __asm__("r0") = init;
	register uint32_t r1 __asm__("r1") = (uint32_t)(uintptr_t)addr;
	register uint32_t r2 __asm__("r2") = len;
	__asm__ volatile("swi 0x0E0000" : "+r"(r0), "+r"(r1), "+r"(r2) :: "r3", "memory");
	return (uint16_t)r0;
}
static inline void swi_bitunpack(const void *src, void *dst, const void *info)
{
	register uint32_t r0 __asm__("r0") = (uint32_t)(uintptr_t)src;
	register uint32_t r1 __asm__("r1") = (uint32_t)(uintptr_t)dst;
	register uint32_t r2 __asm__("r2") = (uint32_t)(uintptr_t)info;
	__asm__ volatile("swi 0x100000" : "+r"(r0), "+r"(r1), "+r"(r2) :: "r3", "memory");
}
static inline void swi_lz77_wram(const void *src, void *dst)
{
	register uint32_t r0 __asm__("r0") = (uint32_t)(uintptr_t)src;
	register uint32_t r1 __asm__("r1") = (uint32_t)(uintptr_t)dst;
	__asm__ volatile("swi 0x110000" : "+r"(r0), "+r"(r1) :: "r2", "r3", "memory");
}
static inline void swi_lz77_vram(const void *src, void *dst)
{
	register uint32_t r0 __asm__("r0") = (uint32_t)(uintptr_t)src;
	register uint32_t r1 __asm__("r1") = (uint32_t)(uintptr_t)dst;
	__asm__ volatile("swi 0x120000" : "+r"(r0), "+r"(r1) :: "r2", "r3", "memory");
}
static inline void swi_huff(const void *src, void *dst)
{
	register uint32_t r0 __asm__("r0") = (uint32_t)(uintptr_t)src;
	register uint32_t r1 __asm__("r1") = (uint32_t)(uintptr_t)dst;
	__asm__ volatile("swi 0x130000" : "+r"(r0), "+r"(r1) :: "r2", "r3", "memory");
}
static inline void swi_rl_wram(const void *src, void *dst)
{
	register uint32_t r0 __asm__("r0") = (uint32_t)(uintptr_t)src;
	register uint32_t r1 __asm__("r1") = (uint32_t)(uintptr_t)dst;
	__asm__ volatile("swi 0x140000" : "+r"(r0), "+r"(r1) :: "r2", "r3", "memory");
}

#endif
