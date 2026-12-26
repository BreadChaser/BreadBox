/* Internal machine state for the Nintendo DS engine. GPL-2.0-or-later.
 * Written from GBATEK (memory map, VRAM, CP15, timers, DMA, IPC, cartridge, 2D PPU, BIOS). */
#ifndef BB_NDS_INTERNAL_H
#define BB_NDS_INTERNAL_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "arm_cpu.h"
#include "nds_core.h"
#include "nds_gpu3d.h"
#include "nds_spu.h"
#include "nds_state.h"

/* Memory sizes (GBATEK: DS Memory Map) */
#define NDS_MAIN_RAM_SIZE   (4u * 1024u * 1024u)
#define NDS_MAIN_RAM_MASK   (NDS_MAIN_RAM_SIZE - 1u)
#define NDS_SWRAM_SIZE      (32u * 1024u)
#define NDS_ARM7_WRAM_SIZE  (64u * 1024u)
#define NDS_ITCM_SIZE       (32u * 1024u)
#define NDS_DTCM_SIZE       (16u * 1024u)
#define NDS_PALETTE_SIZE    (2u * 1024u)
#define NDS_OAM_SIZE        (2u * 1024u)
#define NDS_BIOS9_SIZE      256u
#define NDS_BIOS7_SIZE      256u

/* 4 KiB page-tagged SMC & SPU sample-guard bits for smc_main[] */
#define NDS_SMC_MAIN_PAGES      (NDS_MAIN_RAM_SIZE >> 12)   /* 1024 */
#define NDS_SMC_SWRAM_PAGES     (NDS_SWRAM_SIZE >> 12)      /* 8 */
#define NDS_SMC_ARM7_WRAM_PAGES (NDS_ARM7_WRAM_SIZE >> 12)  /* 16 */
#define NDS_SMC_ITCM_PAGES      (NDS_ITCM_SIZE >> 12)       /* 8 */
#define NDS_SMC_BIT_ARM9        0x01u
#define NDS_SMC_BIT_ARM7        0x02u
#define NDS_SMC_BIT_CODE        0x03u
#define NDS_SMC_BIT_SPU         0x04u
enum {
	NDS_SMC_REG_MAIN = 0,
	NDS_SMC_REG_SWRAM,
	NDS_SMC_REG_ARM7_WRAM,
	NDS_SMC_REG_ITCM
};

typedef struct nds_jit nds_jit;

/* VRAM bank indices and total storage: A..D 128K, E 64K, F 16K, G 16K, H 32K, I 16K = 656K */
enum {
	VRAM_A = 0, VRAM_B, VRAM_C, VRAM_D, VRAM_E, VRAM_F, VRAM_G, VRAM_H, VRAM_I, VRAM_BANK_COUNT
};
#define NDS_VRAM_TOTAL_SIZE (656u * 1024u)

/* Interrupt bit masks (GBATEK: DS Interrupts) */
enum {
	NDS_IRQ_VBLANK    = 1u << 0,
	NDS_IRQ_HBLANK    = 1u << 1,
	NDS_IRQ_VCOUNT    = 1u << 2,
	NDS_IRQ_TIMER0    = 1u << 3,
	NDS_IRQ_TIMER1    = 1u << 4,
	NDS_IRQ_TIMER2    = 1u << 5,
	NDS_IRQ_TIMER3    = 1u << 6,
	NDS_IRQ_RTC       = 1u << 7,
	NDS_IRQ_DMA0      = 1u << 8,
	NDS_IRQ_DMA1      = 1u << 9,
	NDS_IRQ_DMA2      = 1u << 10,
	NDS_IRQ_DMA3      = 1u << 11,
	NDS_IRQ_KEYPAD    = 1u << 12,
	NDS_IRQ_GBASLOT   = 1u << 13,
	NDS_IRQ_IPCSYNC   = 1u << 16,
	NDS_IRQ_IPC_EMPTY = 1u << 17,
	NDS_IRQ_IPC_RECV  = 1u << 18,
	NDS_IRQ_CARD_DATA = 1u << 19,
	NDS_IRQ_CARD_IREQ = 1u << 20,
	NDS_IRQ_GXFIFO    = 1u << 21,
	NDS_IRQ_HINGE     = 1u << 22,
	NDS_IRQ_SPI       = 1u << 23,
	NDS_IRQ_WIFI      = 1u << 24
};

/* Timing constants in 33.513982 MHz master (ARM7) cycles (GBATEK: DS LCD Timing) */
#define NDS_CYCLES_VISIBLE  1536u   /* 256 dots * 6 master cycles */
#define NDS_CYCLES_HBLANK   594u    /* 99 dots * 6 master cycles */
#define NDS_CYCLES_SCANLINE 2130u   /* 355 dots * 6 master cycles */
#define NDS_SCANLINES_VIS   192u
#define NDS_SCANLINES_TOTAL 263u

/* DMA start trigger classes */
enum {
	NDS_DMA_TRIG_IMMEDIATE = 0,
	NDS_DMA_TRIG_VBLANK,
	NDS_DMA_TRIG_HBLANK,
	NDS_DMA_TRIG_DISPLAY,
	NDS_DMA_TRIG_CARD,
	NDS_DMA_TRIG_GXFIFO
};

typedef struct {
	uint32_t ctrl;
	uint32_t dtcm_reg, itcm_reg;
	uint32_t dtcm_base, dtcm_size;
	uint32_t itcm_size;
	bool dtcm_en, dtcm_load;
	bool itcm_en, itcm_load;
	/* MPU config registers (stored for readback by homebrew/libnds init) */
	uint32_t pu_dcachable, pu_icachable, pu_buf;
	uint32_t pu_dperm, pu_iperm;
	uint32_t pu_region[8];
	uint32_t trace_id;
} nds_cp15;

typedef struct {
	uint8_t cnt[VRAM_BANK_COUNT];        /* VRAMCNT_A..I */
	uint16_t abg[32];                    /* 16 KiB pages: 0x06000000..0x0607FFFF */
	uint16_t bbg[8];                     /* 16 KiB pages: 0x06200000..0x0621FFFF */
	uint16_t aobj[16];                   /* 16 KiB pages: 0x06400000..0x0643FFFF */
	uint16_t bobj[8];                    /* 16 KiB pages: 0x06600000..0x0661FFFF */
	uint16_t lcdc[42];                   /* 16 KiB pages: 0x06800000..0x068A7FFF */
	uint16_t arm7[16];                   /* 16 KiB pages: ARM7 0x06000000..0x0603FFFF */
	uint16_t extpal_abg[4];              /* 8 KiB slots 0..3 */
	uint16_t extpal_aobj;                /* 8 KiB slot */
	uint16_t extpal_bbg[4];              /* 8 KiB slots 0..3 */
	uint16_t extpal_bobj;                /* 8 KiB slot */
	uint16_t tex[4];                     /* 128 KiB 3D texture slots 0..3 (A..D mst=3) */
	uint16_t texpal[6];                  /* 16 KiB 3D texture palette slots 0..5 (E/F/G mst=3) */
	uint32_t bank_ver[VRAM_BANK_COUNT];  /* M4: dirty generation per VRAM bank */
	uint32_t map_ver;                    /* M4: dirty generation on VRAMCNT remaps */
	uint8_t data[NDS_VRAM_TOTAL_SIZE];
} nds_vram;

typedef struct {
	uint16_t reload;
	uint16_t cnt;
	uint16_t counter;
	uint32_t sub_cycles;                 /* fractional cycles under prescaler */
} nds_timer;

typedef struct {
	uint32_t sad, dad;
	uint32_t cnt;
	uint32_t fill;                       /* ARM9 DMAxFILL only */
	uint32_t cur_sad, cur_dad, cur_len;
	bool active;
} nds_dma_ch;

typedef struct {
	uint32_t buf[16];
	uint8_t head, tail, count;
	uint32_t last_read;
} nds_fifo;

typedef struct {
	uint16_t sync[2];                    /* [0]=ARM9, [1]=ARM7 IPCSYNC */
	uint16_t fifocnt[2];                 /* [0]=ARM9, [1]=ARM7 IPCFIFOCNT */
	nds_fifo fifo[2];                    /* [0]=9->7, [1]=7->9 */
} nds_ipc;

typedef struct {
	uint16_t auxspicnt;
	uint8_t auxspidata;
	uint32_t romctrl;
	uint8_t cmd[8];
	uint32_t read_addr;
	uint32_t block_len;                  /* bytes remaining in current transfer */
	uint32_t block_pos;
	uint32_t cur_word;
	bool word_ready;
	uint32_t chip_id;
} nds_cart;

typedef struct {
	uint16_t cnt;
	uint8_t data;
	uint8_t tsc_cmd;
	uint16_t tsc_out;
	uint8_t tsc_byte;
	uint8_t pmic_reg[5];
	uint8_t pmic_cmd;
	uint8_t pmic_stage;
	uint8_t fw_cmd;
	uint32_t fw_addr;
	uint8_t fw_stage;
	uint8_t fw_status;
	bool cs_active;
	uint8_t fw_header[0x200];
	uint8_t fw_user[0x600]; /* 0x3FA00..0x3FFFF: WFC settings (0x3FA00..0x3FDFF) + User slots (0x3FE00..0x3FFFF) */
} nds_spi;

typedef struct {
	uint8_t reg;
	uint8_t status1, status2;
	uint8_t year, month, day, dow, hour, min, sec;
	uint8_t alarm1[3], alarm2[3], adj, free_reg;
	uint32_t cyc_acc;
	uint8_t cmd, bit_pos, byte_pos, cur_byte, out_bit, buf_len;
	uint8_t buf[8];
	bool active, reading;
} nds_rtc;

typedef struct {
	uint16_t divcnt;
	int64_t div_num, div_den, div_res, div_rem;
	uint16_t sqrtcnt;
	uint64_t sqrt_param;
	uint32_t sqrt_res;
} nds_math;

typedef struct {
	uint32_t dispcnt;
	uint16_t bgcnt[4];
	uint16_t bghofs[4], bgvofs[4];
	int16_t bgpa[2], bgpb[2], bgpc[2], bgpd[2];     /* BG2=[0], BG3=[1] */
	int32_t bgx[2], bgy[2];                         /* latched reference registers */
	int32_t ref_x[2], ref_y[2];                     /* internal running ref coords */
	int32_t ref_x_mos[2], ref_y_mos[2];             /* mosaic-latched affine ref coords */
	uint16_t winh[2], winv[2], winin, winout;
	uint16_t mosaic;
	uint16_t bldcnt, bldalpha, bldy;
	uint16_t master_bright;
	uint16_t raw_line[BB_NDS_SCREEN_W];             /* pre-master-brightness BGR555 row for DISPCAPCNT */
	uint16_t fb[BB_NDS_SCREEN_W * BB_NDS_SCREEN_H]; /* RGB565 output of this engine */
} nds_ppu_engine;

typedef struct {
	bool active;
	uint32_t mask;
	uint32_t ret_pc;
	uint32_t saved_cpsr;
} nds_intr_wait;

struct bb_nds {
	bb_arm arm9;
	bb_arm arm7;
	nds_cp15 cp15;

	/* RAM & memory arrays */
	uint8_t main_ram[NDS_MAIN_RAM_SIZE];
	uint8_t swram[NDS_SWRAM_SIZE];
	uint8_t arm7_wram[NDS_ARM7_WRAM_SIZE];
	uint8_t itcm[NDS_ITCM_SIZE];
	uint8_t dtcm[NDS_DTCM_SIZE];
	uint8_t palette[NDS_PALETTE_SIZE];
	uint8_t oam[NDS_OAM_SIZE];
	uint8_t bios9[NDS_BIOS9_SIZE];
	uint8_t bios7[NDS_BIOS7_SIZE];
	nds_vram vram;

	/* Cartridge ROM source */
	const uint8_t *rom_ptr;
	uint32_t rom_size;
	bb_nds_rom_source rom_src;
	bool rom_loaded;
	uint8_t header_copy[0x200];

	/* Shared & per-CPU control registers */
	uint8_t wramcnt;                     /* 0x04000247 */
	uint16_t exmemcnt;                   /* 0x04000204 (shared, ARM9 R/W, ARM7 partial) */
	uint16_t powcnt1;                    /* 0x04000304 ARM9 */
	uint16_t powcnt2;                    /* 0x04000304 ARM7 */
	uint8_t postflg[2];                  /* [0]=ARM9, [1]=ARM7 */
	uint16_t dispstat[2];                /* [0]=ARM9, [1]=ARM7 */
	uint16_t vcount;                     /* 0..262 */
	uint16_t rcnt;                       /* 0x04000134 ARM7 */
	uint32_t dispcapcnt;                 /* 0x04000064 ARM9 Display Capture */
	bool capture_active;                 /* latched at scanline 0 when DISPCAPCNT[31]=1 */

	/* Interrupts: [0]=ARM9, [1]=ARM7 */
	uint32_t ime[2];
	uint32_t ie[2];
	uint32_t if_reg[2];

	/* Input & touch */
	uint16_t keyinput;                   /* active-low bits 0..9 */
	uint16_t keycnt[2];
	uint16_t extkeyin;                   /* active-low ARM7: X, Y, pen, hinge */
	bool touching;
	unsigned touch_x, touch_y;

	/* Subsystems */
	nds_timer timer[2][4];
	nds_dma_ch dma[2][4];
	nds_ipc ipc;
	nds_cart cart;
	nds_spi spi;
	nds_rtc rtc;
	nds_math math;
	nds_ppu_engine ppu[2];               /* [0]=Engine A (Main), [1]=Engine B (Sub) */
	nds_gpu3d *gpu3d;                    /* M8: Lazy-allocated 3D geometry engine & rasterizer */
	nds_spu spu;                         /* M6: ARM7 16-channel SPU + Capture + SPSC ring */
	nds_backup backup;                   /* M7: Cartridge SPI Flash/EEPROM backup */
	nds_intr_wait intr_wait[2];

	/* Scheduler counters */
	uint64_t master_cycles;
	uint32_t frame_count;
	uint16_t sched_line;                 /* 0..262 scanline for mid-frame save/resume */
	uint16_t sched_line_cyc;             /* 0..2129 cycles elapsed in current scanline */
	uint8_t  sched_phase;                /* 0=pre-line, 1=visible, 2=hblank */
	uint32_t a9_debt;                    /* exact ARM9 cycle overshoot debt */
	uint32_t a7_debt;                    /* exact ARM7 cycle overshoot debt */
	uint32_t sched_max_step;             /* 0 = production default, >0 = forced max master step (e.g. 1 for 1-cyc ref) */
	uint8_t  running_cpu;                /* 0 = ARM9, 1 = ARM7, 2 = none */
	bool     in_arm9_step;               /* true while ARM9 is executing ahead of ARM7 inside current step */
	uint64_t a9_step_start_cyc;
	uint32_t a9_step_debt0;
	uint32_t a9_step_budget_m;
	uint32_t a7_caught_up_m;
	uint64_t a7_step_start_cyc;
	uint32_t a7_step_debt0;
	uint32_t a7_yield_m;
	uint32_t dev_caught_up_m;
	uint8_t  timer_active_mask;          /* bits 0..3: ARM9 ch 0..3, bits 4..7: ARM7 ch 0..3 */
	uint32_t timer_next_irq_m;           /* master cycles until next IRQ/cascade timer overflow */
	uint32_t timer_pending_m;            /* deferred master cycles awaiting nds_timers_flush() */
	uint32_t rtc_pending_m;              /* deferred master cycles awaiting nds_rtc_flush() */
	uint16_t spec_slice;                 /* adaptive speculative dual-CPU slice ceiling (64..512) */

/* M5: 4 KiB page-tagged SMC & speculative shared-page tracking.
 * Layout relative to smc_main[0] is fixed for 1-instruction ARMv6K LDRB/STRB imm12 offsets:
 *   +0    : smc_main[1024]
 *   +1024 : rw_dirty_main[1024]
 *   +2048 : spec_r9[1024]
 *   +3072 : spec_w9[1024] */
#define NDS_SPEC_UNDO_MAX       2048u
#define NDS_UNDO_REG_MAIN       0x00000000u
#define NDS_UNDO_REG_PAL        0x20000000u
#define NDS_UNDO_REG_DTCM       0x40000000u
#define NDS_UNDO_REG_OAM        0x60000000u
#define NDS_UNDO_REG_ARM7_WRAM  0x80000000u
#define NDS_UNDO_REG_ITCM       0xC0000000u
#define NDS_UNDO_REG_SWRAM      0xE0000000u
#define NDS_UNDO_REG_MASK       0xE0000000u
#define NDS_UNDO_OFF_MASK       0x003FFFFCu

	uint8_t smc_main[NDS_SMC_MAIN_PAGES];
	uint8_t rw_dirty_main[NDS_SMC_MAIN_PAGES];
	uint8_t spec_r9[NDS_SMC_MAIN_PAGES];
	uint8_t spec_w9[NDS_SMC_MAIN_PAGES];
	uint8_t smc_swram[NDS_SMC_SWRAM_PAGES];
	uint8_t smc_arm7_wram[NDS_SMC_ARM7_WRAM_PAGES];
	uint8_t smc_itcm[NDS_SMC_ITCM_PAGES];
	uint8_t spec_epoch;
	uint8_t spec_fail_streak;
	uint16_t spec_backoff;
	bool    spec_active;
	bool    spec_abort;
	uint32_t *spec_undo_ptr;
	uint32_t *spec_undo_end;
	uint32_t *spec_a7_undo_base;
	uint32_t spec_undo[NDS_SPEC_UNDO_MAX * 2u];
	uint64_t spec_slices_ok;
	uint64_t spec_slices_conflict;
	uint64_t spec_slices_abort;
	bool skip_video;
	nds_jit *jit;

	/* M4: dirty-version counters & deferred GPU 2D scanline capture hooks */
	uint32_t ppu_ver[2];
	uint32_t pal_ver[2];
	uint32_t oam_ver[2];
	bool gpu2d_defer;
	void *gpu2d_ctx;
	void (*gpu2d_on_hblank)(bb_nds *nds, unsigned y);
	void (*gpu2d_on_midframe_write)(bb_nds *nds, unsigned eng_mask);

	/* M8: optional hardware 3D (PICA200) swap & lazy SW-materialization hooks */
	bool gpu3d_hw_ready;
	void *gpu3d_ctx;
	bool (*gpu3d_on_swap)(bb_nds *nds, nds_gpu3d *g);
	void (*gpu3d_materialize_sw)(bb_nds *nds, nds_gpu3d *g);
};

/* ---- Little-endian buffer helpers ------------------------------------------ */
static inline uint16_t nds_rd16(const uint8_t *p)
{
	return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}
static inline uint32_t nds_rd32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static inline void nds_wr16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
}
static inline void nds_wr32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}

/* ---- Module prototypes ----------------------------------------------------- */
/* nds_cp15.c */
void nds_cp15_reset(bb_nds *nds);
bool nds_cp15_read(void *ctx, unsigned cp, unsigned op1, unsigned crn, unsigned crm, unsigned op2, uint32_t *val);
bool nds_cp15_write(void *ctx, unsigned cp, unsigned op1, unsigned crn, unsigned crm, unsigned op2, uint32_t val);

/* nds_vram.c */
void nds_vram_reset(nds_vram *v);
void nds_vram_write_cnt(nds_vram *v, unsigned bank, uint8_t val);
uint8_t  nds_vram_read8(const nds_vram *v, uint32_t addr, bool is_arm7);
uint16_t nds_vram_read16(const nds_vram *v, uint32_t addr, bool is_arm7);
uint32_t nds_vram_read32(const nds_vram *v, uint32_t addr, bool is_arm7);
void nds_vram_write8(nds_vram *v, uint32_t addr, uint8_t val, bool is_arm7);
void nds_vram_write16(nds_vram *v, uint32_t addr, uint16_t val, bool is_arm7);
void nds_vram_write32(nds_vram *v, uint32_t addr, uint32_t val, bool is_arm7);
/* Direct PPU VRAM readers (space: 0=ABG, 1=BBG, 2=AOBJ, 3=BOBJ, 4=LCDC) */
#define NDS_VRAM_PAGE_MULTI ((const uint8_t *)(uintptr_t)1u)
const uint8_t *nds_vram_ppu_page_ptr(const nds_vram *v, unsigned space, uint32_t offset);
uint8_t  nds_vram_ppu_read8(const nds_vram *v, unsigned space, uint32_t offset);
uint16_t nds_vram_ppu_read16(const nds_vram *v, unsigned space, uint32_t offset);
uint16_t nds_vram_extpal_bg(const nds_vram *v, unsigned eng, unsigned slot, unsigned index);
uint16_t nds_vram_extpal_obj(const nds_vram *v, unsigned eng, unsigned index);
uint8_t  nds_vram_tex_read8(const nds_vram *v, uint32_t offset);
uint16_t nds_vram_tex_read16(const nds_vram *v, uint32_t offset);
uint16_t nds_vram_texpal_read16(const nds_vram *v, uint32_t offset);
uint32_t nds_vram_space_ver(const nds_vram *v, unsigned space);
uint32_t nds_vram_extpal_ver(const nds_vram *v, unsigned eng, bool is_obj);
uint32_t nds_vram_tex_ver(const nds_vram *v);
uint32_t nds_vram_texpal_ver(const nds_vram *v);

/* nds_mem.c */
bb_arm_bus nds_bus_arm9(bb_nds *nds);
bb_arm_bus nds_bus_arm7(bb_nds *nds);
uint8_t  nds_arm9_read8(bb_nds *nds, uint32_t addr);
uint16_t nds_arm9_read16(bb_nds *nds, uint32_t addr);
uint32_t nds_arm9_read32(bb_nds *nds, uint32_t addr);
void nds_arm9_write8(bb_nds *nds, uint32_t addr, uint8_t val);
void nds_arm9_write16(bb_nds *nds, uint32_t addr, uint16_t val);
void nds_arm9_write32(bb_nds *nds, uint32_t addr, uint32_t val);
uint8_t  nds_arm7_read8(bb_nds *nds, uint32_t addr);
uint16_t nds_arm7_read16(bb_nds *nds, uint32_t addr);
uint32_t nds_arm7_read32(bb_nds *nds, uint32_t addr);
void nds_arm7_write8(bb_nds *nds, uint32_t addr, uint8_t val);
void nds_arm7_write16(bb_nds *nds, uint32_t addr, uint16_t val);
void nds_arm7_write32(bb_nds *nds, uint32_t addr, uint32_t val);

/* nds_cart.c */
void nds_cart_reset(bb_nds *nds);
size_t nds_rom_read(const bb_nds *nds, uint32_t offset, void *dst, size_t len);
uint32_t nds_cart_read_io(bb_nds *nds, unsigned cpu_idx, uint32_t addr, unsigned size);
void nds_cart_write_io(bb_nds *nds, unsigned cpu_idx, uint32_t addr, uint32_t val, unsigned size);
uint32_t nds_cart_read_data(bb_nds *nds, unsigned cpu_idx);

/* nds_io.c */
void nds_irq_raise(bb_nds *nds, unsigned cpu_idx, uint32_t mask);
void nds_irq_update(bb_nds *nds, unsigned cpu_idx);
uint32_t nds_io_read(bb_nds *nds, unsigned cpu_idx, uint32_t addr, unsigned size);
void nds_io_write(bb_nds *nds, unsigned cpu_idx, uint32_t addr, uint32_t val, unsigned size);
void nds_math_reset(nds_math *m);
void nds_spi_reset(nds_spi *s);
void nds_spi_transfer_byte(bb_nds *nds, uint8_t val);

/* nds_rtc_spi.c */
void nds_rtc_reset(bb_nds *nds);
void nds_rtc_step(bb_nds *nds, uint32_t master_cycles);
void nds_rtc_flush(bb_nds *nds);
uint8_t nds_rtc_read(const bb_nds *nds);
void nds_rtc_write(bb_nds *nds, uint8_t val);

/* nds_timer.c */
void nds_timers_reset(bb_nds *nds);
void nds_timers_recompute(bb_nds *nds);
void nds_timers_defer(bb_nds *nds, uint32_t master_cycles);
void nds_timers_flush(bb_nds *nds);
void nds_timers_step(bb_nds *nds, uint32_t master_cycles);
uint32_t nds_timers_next_event(const bb_nds *nds);
uint16_t nds_timer_read(const bb_nds *nds, unsigned cpu_idx, unsigned ch, bool high);
void nds_timer_write(bb_nds *nds, unsigned cpu_idx, unsigned ch, bool high, uint16_t val);

/* nds_dma.c */
void nds_dma_reset(bb_nds *nds);
uint32_t nds_dma_read(const bb_nds *nds, unsigned cpu_idx, unsigned ch, unsigned reg);
void nds_dma_write(bb_nds *nds, unsigned cpu_idx, unsigned ch, unsigned reg, uint32_t val);
void nds_dma_trigger(bb_nds *nds, unsigned cpu_idx, unsigned trig);

/* nds_ipc.c */
void nds_ipc_reset(bb_nds *nds);
uint16_t nds_ipc_read_sync(const bb_nds *nds, unsigned cpu_idx);
void nds_ipc_write_sync(bb_nds *nds, unsigned cpu_idx, uint16_t val);
uint16_t nds_ipc_read_fifocnt(const bb_nds *nds, unsigned cpu_idx);
void nds_ipc_write_fifocnt(bb_nds *nds, unsigned cpu_idx, uint16_t val);
void nds_ipc_fifo_send(bb_nds *nds, unsigned cpu_idx, uint32_t val);
uint32_t nds_ipc_fifo_recv(bb_nds *nds, unsigned cpu_idx);

/* nds_bios.c */
void nds_bios_install_stubs(bb_nds *nds);
void nds_bios_direct_boot(bb_nds *nds);
bool nds_bios_swi9(void *ctx, bb_arm *cpu, uint32_t comment);
bool nds_bios_swi7(void *ctx, bb_arm *cpu, uint32_t comment);

/* nds_ppu.c */
void nds_ppu_reset(bb_nds *nds);
uint32_t nds_ppu_read_reg(const bb_nds *nds, unsigned eng, uint32_t off, unsigned size);
void nds_ppu_write_reg(bb_nds *nds, unsigned eng, uint32_t off, uint32_t val, unsigned size);
void nds_ppu_vblank_latch(bb_nds *nds);
void nds_ppu_vblank_end_capture(bb_nds *nds);
void nds_ppu_capture_line(bb_nds *nds, unsigned y);
void nds_ppu_render_engine_line(bb_nds *nds, unsigned eng, unsigned y, bool advance_affine);
void nds_ppu_render_scanline(bb_nds *nds, unsigned y);

/* nds_sched.c */
void nds_sched_sync_peer(bb_nds *nds);
void nds_sched_sync_devices(bb_nds *nds);
void nds_sched_yield_cpu(bb_nds *nds, unsigned cpu_idx);
uint32_t nds_sched_spec_elapsed_m(const bb_nds *nds, unsigned cpu_idx);
void nds_sched_set_max_step(bb_nds *nds, uint32_t max_step);
void nds_sched_step_master(bb_nds *nds, uint32_t master_cycles);
bool nds_sched_try_spec_for_test(bb_nds *nds, uint32_t step);

/* jit/nds_jit.c */
void nds_jit_destroy(bb_nds *nds);
void nds_jit_on_reset(bb_nds *nds);
void nds_jit_smc_hit(bb_nds *nds, unsigned region, uint32_t offset);
bool nds_jit_word_is_code(const bb_nds *nds, unsigned region, uint32_t offset);
void nds_jit_on_wramcnt_change(bb_nds *nds);
void nds_jit_on_vramcnt_change(bb_nds *nds);
void nds_jit_on_cp15_change(bb_nds *nds);
void nds_jit_set_main_sync(bb_nds *nds, bool need_sync);
void nds_jit_set_spec_mode(bb_nds *nds, uint8_t epoch);
uint64_t nds_jit_run_cpu(bb_nds *nds, unsigned cpu_idx, uint64_t cycles);
uint64_t nds_jit_active_elapsed(const bb_nds *nds, unsigned cpu_idx, bool *in_jit);

#endif
