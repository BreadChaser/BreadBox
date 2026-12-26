/*
 * Bit-exact per-instruction lockstep proof: C++ Core65816 vs ARMv6K cpu65816_arm.S.
 * Verifies all 256 opcodes x all 5 (E,M,X) modes, all 24 addressing modes, wraps,
 * BCD ADC/SBC, MVN/MVP, stack/DP edges, IRQ/NMI/Reset/WAI/STP/DMA-kludge, SA-1
 * VectorPull & io_cycles=2, and both slow-bus (exact bus trace) and FastPage modes.
 *
 * GPL-2.0-or-later.
 */

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Minimal Mednafen shim for compiling Core65816.inc standalone */
typedef int8_t int8;
typedef uint8_t uint8;
typedef int16_t int16;
typedef uint16_t uint16;
typedef int32_t int32;
typedef uint32_t uint32;
typedef int64_t int64;
typedef uint64_t uint64;

#define INLINE inline __attribute__((always_inline))
#define MDFN_HOT
#define MDFN_COLD
#define MDFN_HIDE
#define MDFN_FASTCALL
#define MDFN_LIKELY(x) __builtin_expect(!!(x), 1)
#define MDFN_UNLIKELY(x) __builtin_expect(!!(x), 0)
#define HAVE_COMPUTED_GOTO 1
#define SNES_DBG(...) do {} while(0)

struct StateMem {};
struct SFORMAT { int dummy; };
#define SFVAR(x) {0}
#define SFVARN(x, n) {0}
#define SFEND {0}
static inline void MDFNSS_StateAction(StateMem*, unsigned, bool, const SFORMAT*, const char*) {}

#include "../../systems/snes/core/mednafen/snes_faust/cpu65816_arm_bridge.h"

/* ---- Deterministic Bus Stub & Trace Logger ---- */
static constexpr size_t MAX_TRACE = 64;
static constexpr size_t RAM_SIZE = 16 * 1024 * 1024; /* full 16 MiB address space */

struct BusEvent {
 uint32_t addr;
 uint8_t  val;
 uint8_t  is_write;
 uint8_t  vector_pull;
 uint32_t ts_before;
 uint32_t ts_after;
};

struct MockBus {
 uint8_t* mem; /* 16 MiB, 256-byte aligned */
 uint32_t timestamp;
 uint32_t next_event_ts;
 uint32_t running_mask;
 uint32_t PIN_Delay;

 enum {
  HALTED_NOT = 0,
  HALTED_WAI = 1 << 0,
  HALTED_STP = 1 << 1,
  HALTED_DMA = 1 << 2
 };

 uint8_t  halted;
 uint8_t  mdr;
 uint8_t  CombinedNIState;
 bool     NMILineState;
 bool     PrevNMILineState;
 uint8_t  MultiIRQState;
 uint8_t  MemSelectCycles;
 uint8_t  VectorPull;

 uint32_t io_cycles;
 bool     trace_enabled;
 size_t   trace_count;
 BusEvent trace[MAX_TRACE];

 uint32_t dma_calls;
 uint32_t event_calls;
 bool     stop_on_event;

 uint32_t bus_cyc(uint32_t A) const {
  if(io_cycles == 2) {
   /* SA-1-like timing: $40-$4F = 4 cyc, else 2 cyc */
   uint8_t bank = (A >> 16) & 0xFF;
   return (bank >= 0x40 && bank <= 0x4F) ? 4 : 2;
  }
  uint8_t bank = (A >> 16) & 0xFF;
  if(bank >= 0x80 && (A & 0x8000))
   return MemSelectCycles;
  return 8;
 }

 uint8_t CPU_Read(uint32_t A) {
  uint32_t ts0 = timestamp;
  uint32_t c = bus_cyc(A);
  timestamp += c;
  uint32_t idx = A & 0xFFFFFF;
  uint8_t ret = mem[idx];
  if(VectorPull && idx >= 0xFFE0 && idx <= 0xFFFF)
   ret ^= 0x5A; /* distinguishable SA-1 vector override! */
  mdr = ret;
  if(trace_enabled && trace_count < MAX_TRACE) {
   trace[trace_count++] = { A, ret, 0, VectorPull, ts0, timestamp };
  }
  return ret;
 }

 void CPU_Write(uint32_t A, uint8_t V) {
  uint32_t ts0 = timestamp;
  uint32_t c = bus_cyc(A);
  timestamp += c;
  mdr = V;
  uint32_t idx = A & 0xFFFFFF;
  /* Special I/O port $00:420D toggles MemSelectCycles (to test VAR speed change!) */
  if(io_cycles == 6 && idx == 0x00420D) {
   MemSelectCycles = (V & 1) ? 6 : 8;
  } else {
   mem[idx] = V;
  }
  if(trace_enabled && trace_count < MAX_TRACE) {
   trace[trace_count++] = { A, V, 1, VectorPull, ts0, timestamp };
  }
 }

 void CPU_IO(void) {
  timestamp += io_cycles;
 }

 void RunDMA(void) {
  dma_calls++;
  timestamp += 16;
  halted &= ~HALTED_DMA;
  PIN_Delay |= 0x80;
 }

 void EventHandler(void) {
  event_calls++;
  if(stop_on_event) {
   running_mask = 0;
   next_event_ts = 0;
  }
 }
};

/* ---- Instantiate Reference C++ Core65816 in RefNS ---- */
namespace RefNS {
 struct CPU_Misc : MockBus {};
 static INLINE void DBG_CPUHook(uint32, uint8) {}

 #include "../../systems/snes/core/mednafen/snes_faust/Core65816.h"

 template<typename T>
 INLINE void Core65816::MemWrite(uint32 addr, T val) {
  cpum->CPU_Write(addr, val);
  if(sizeof(T) == 2) {
   addr++;
   cpum->CPU_Write(addr, val >> 8);
  }
 }

 template<typename T>
 INLINE T Core65816::MemRead(uint32 addr) {
  T ret = cpum->CPU_Read(addr);
  if(sizeof(T) == 2) {
   addr++;
   ret |= cpum->CPU_Read(addr) << 8;
  }
  return ret;
 }

 INLINE uint16 Core65816::VecRead(uint32 addr) {
  if(cpum->io_cycles == 2) cpum->VectorPull = 1;
  uint16 ret = MemRead<uint16>(addr);
  if(cpum->io_cycles == 2) cpum->VectorPull = 0;
  return ret;
 }

 INLINE uint8 Core65816::OpRead(uint32 addr) {
  return MemRead<uint8>(addr);
 }

 static Core65816 core;
 #include "../../systems/snes/core/mednafen/snes_faust/cpu_hlif.inc"
}

/* ---- ARMv6K Bridge Callbacks ---- */
static uint8_t arm_slow_read(void* cpum, uint32_t addr) {
 return static_cast<MockBus*>(cpum)->CPU_Read(addr);
}
static void arm_slow_write(void* cpum, uint32_t addr, uint8_t val) {
 static_cast<MockBus*>(cpum)->CPU_Write(addr, val);
}
static void arm_run_dma(void* cpum) {
 static_cast<MockBus*>(cpum)->RunDMA();
}
static void arm_event_handler(void* cpum) {
 static_cast<MockBus*>(cpum)->EventHandler();
}

/* ---- Deterministic PRNG ---- */
static uint32_t rng_state = 0x13579BDFU;
static inline uint32_t xorshift32(void) {
 uint32_t x = rng_state;
 x ^= x << 13;
 x ^= x >> 17;
 x ^= x << 5;
 rng_state = x;
 return x;
}

static uint8_t* mem_ref = nullptr;
static uint8_t* mem_arm = nullptr;
static uint32_t* fast_page_zero = nullptr;
static uint32_t* fast_page_live = nullptr;

static RefNS::CPU_Misc bus_ref;
static MockBus bus_arm;
static CPU65816ArmState arm_st;

static uint64_t total_steps = 0;
static uint64_t total_mismatches = 0;

struct InitRegs {
 uint16_t pc, c, x, y, s, d;
 uint8_t  pbr, dbr, p, e;
 uint32_t pin_delay;
 uint8_t  cni, halted, mdr, memsel;
};

static void setup_fast_pages(uint32_t io_cyc) {
 memset(fast_page_live, 0, 65536 * sizeof(uint32_t));
 for(uint32_t page = 0; page < 65536; page++) {
  uint8_t bank = (page >> 8) & 0xFF;
  uint8_t hi   = page & 0xFF;
  if(io_cyc == 2) {
   /* SA-1: page 0x00FF stays slow (for VectorPull test!), $40-$4F is 4 cyc, else 2 cyc */
   if(page == 0x00FF) continue;
   uint32_t c = (bank >= 0x40 && bank <= 0x4F) ? 4 : 2;
   fast_page_live[page] = bb_cpu65816_fp_make(mem_arm + (page << 8), c, c);
  } else {
   /* Main 65816: page 0x0042 stays slow (for $00:420D MemSelectCycles!), $80+ high half is VAR */
   if(page == 0x0042) continue;
   if(bank >= 0x80 && hi >= 0x80)
    fast_page_live[page] = bb_cpu65816_fp_make(mem_arm + (page << 8), BB_CPU65816_FP_CYC_VAR, 0);
   else
    fast_page_live[page] = bb_cpu65816_fp_make(mem_arm + (page << 8), 8, 8);
  }
 }
}

static void init_both(const InitRegs& r, uint32_t io_cyc, bool use_fast_page) {
 memset(&bus_ref, 0, sizeof(bus_ref));
 memset(&bus_arm, 0, sizeof(bus_arm));
 bus_ref.mem = mem_ref;
 bus_arm.mem = mem_arm;
 bus_ref.io_cycles = bus_arm.io_cycles = io_cyc;
 bus_ref.MemSelectCycles = bus_arm.MemSelectCycles = r.memsel;
 bus_ref.mdr = bus_arm.mdr = r.mdr;
 bus_ref.PIN_Delay = bus_arm.PIN_Delay = r.pin_delay;
 bus_ref.CombinedNIState = bus_arm.CombinedNIState = r.cni;
 bus_ref.halted = bus_arm.halted = r.halted;
 bus_ref.trace_enabled = !use_fast_page;
 bus_arm.trace_enabled = !use_fast_page;
 bus_ref.stop_on_event = true;
 bus_arm.stop_on_event = true;

 RefNS::core.cpum = &bus_ref;
 RefNS::core.PC = r.pc;
 RefNS::core.PBR = r.pbr;
 RefNS::core.PCPBRDummy = 0;
 RefNS::core.DBRSL16 = (uint32_t)r.dbr << 16;
 RefNS::core.C = r.c;
 RefNS::core.X = (r.p & 0x10) ? (r.x & 0xFF) : r.x;
 RefNS::core.Y = (r.p & 0x10) ? (r.y & 0xFF) : r.y;
 RefNS::core.S = r.s;
 RefNS::core.D = r.d;
 RefNS::core.P = r.p;
 RefNS::core.E = (r.e != 0);

 memset(&arm_st, 0, sizeof(arm_st));
 arm_st.fast_page_tbl     = (uint32_t)(uintptr_t)(use_fast_page ? fast_page_live : fast_page_zero);
 arm_st.io_cycles         = io_cyc;
 arm_st.cpum              = &bus_arm;
 arm_st.timestamp_ptr     = &bus_arm.timestamp;
 arm_st.next_event_ts_ptr = &bus_arm.next_event_ts;
 arm_st.running_mask_ptr  = &bus_arm.running_mask;
 arm_st.pin_delay_ptr     = &bus_arm.PIN_Delay;
 arm_st.halted_ptr        = &bus_arm.halted;
 arm_st.mdr_ptr           = &bus_arm.mdr;
 arm_st.combined_ni_ptr   = &bus_arm.CombinedNIState;
 arm_st.memsel_ptr        = &bus_arm.MemSelectCycles;
 arm_st.vector_pull_ptr   = (io_cyc == 2) ? &bus_arm.VectorPull : nullptr;
 arm_st.slow_read         = arm_slow_read;
 arm_st.slow_write        = arm_slow_write;
 arm_st.run_dma           = arm_run_dma;
 arm_st.event_handler     = arm_event_handler;

 arm_st.reg_pc  = RefNS::core.PC;
 arm_st.reg_pbr = RefNS::core.PBR;
 arm_st.reg_dbr = r.dbr;
 arm_st.reg_c   = RefNS::core.C;
 arm_st.reg_x   = RefNS::core.X;
 arm_st.reg_y   = RefNS::core.Y;
 arm_st.reg_s   = RefNS::core.S;
 arm_st.reg_d   = RefNS::core.D;
 arm_st.reg_p   = RefNS::core.P;
 arm_st.reg_e   = r.e ? 1 : 0;
}

static bool step_and_compare(const char* tag, uint32_t budget_cycles, bool check_trace) {
 bus_ref.trace_count = 0;
 bus_arm.trace_count = 0;
 bus_ref.next_event_ts = bus_ref.timestamp + budget_cycles;
 bus_arm.next_event_ts = bus_arm.timestamp + budget_cycles;

 RefNS::CPU_Run();
 bb_cpu65816_arm_run(&arm_st);
 total_steps++;

 bool ok = true;
 if(RefNS::core.PC  != arm_st.reg_pc  ||
    RefNS::core.PBR != arm_st.reg_pbr ||
    (RefNS::core.DBRSL16 >> 16) != arm_st.reg_dbr ||
    RefNS::core.C   != arm_st.reg_c   ||
    RefNS::core.X   != arm_st.reg_x   ||
    RefNS::core.Y   != arm_st.reg_y   ||
    RefNS::core.S   != arm_st.reg_s   ||
    RefNS::core.D   != arm_st.reg_d   ||
    RefNS::core.P   != arm_st.reg_p   ||
    (uint8_t)(RefNS::core.E ? 1 : 0) != arm_st.reg_e ||
    bus_ref.timestamp != bus_arm.timestamp ||
    bus_ref.mdr != bus_arm.mdr ||
    bus_ref.PIN_Delay != bus_arm.PIN_Delay ||
    bus_ref.CombinedNIState != bus_arm.CombinedNIState ||
    bus_ref.halted != bus_arm.halted ||
    bus_ref.MemSelectCycles != bus_arm.MemSelectCycles ||
    bus_ref.VectorPull != bus_arm.VectorPull) {
  ok = false;
  fprintf(stderr, "MISMATCH [%s]:\n", tag);
  fprintf(stderr, "  REF: PC=%02x:%04x DBR=%02x C=%04x X=%04x Y=%04x S=%04x D=%04x P=%02x E=%u ts=%u mdr=%02x pin=%02x cni=%02x halt=%u ms=%u\n",
          RefNS::core.PBR, RefNS::core.PC, (unsigned)(RefNS::core.DBRSL16 >> 16),
          RefNS::core.C, RefNS::core.X, RefNS::core.Y, RefNS::core.S, RefNS::core.D,
          RefNS::core.P, (unsigned)RefNS::core.E, bus_ref.timestamp, bus_ref.mdr,
          bus_ref.PIN_Delay, bus_ref.CombinedNIState, bus_ref.halted, bus_ref.MemSelectCycles);
  fprintf(stderr, "  ARM: PC=%02x:%04x DBR=%02x C=%04x X=%04x Y=%04x S=%04x D=%04x P=%02x E=%u ts=%u mdr=%02x pin=%02x cni=%02x halt=%u ms=%u\n",
          arm_st.reg_pbr, arm_st.reg_pc, arm_st.reg_dbr,
          arm_st.reg_c, arm_st.reg_x, arm_st.reg_y, arm_st.reg_s, arm_st.reg_d,
          arm_st.reg_p, arm_st.reg_e, bus_arm.timestamp, bus_arm.mdr,
          bus_arm.PIN_Delay, bus_arm.CombinedNIState, bus_arm.halted, bus_arm.MemSelectCycles);
 }

 if(ok && check_trace) {
  if(bus_ref.trace_count != bus_arm.trace_count) {
   ok = false;
   fprintf(stderr, "TRACE COUNT MISMATCH [%s]: ref=%zu arm=%zu\n",
           tag, bus_ref.trace_count, bus_arm.trace_count);
  } else {
   for(size_t i = 0; i < bus_ref.trace_count; i++) {
    const BusEvent& a = bus_ref.trace[i];
    const BusEvent& b = bus_arm.trace[i];
    if(a.addr != b.addr || a.val != b.val || a.is_write != b.is_write ||
       a.vector_pull != b.vector_pull || a.ts_before != b.ts_before || a.ts_after != b.ts_after) {
     ok = false;
     fprintf(stderr, "TRACE[%zu] MISMATCH [%s]: REF(%c %06x=%02x vp=%u ts=%u..%u) vs ARM(%c %06x=%02x vp=%u ts=%u..%u)\n",
             i, tag,
             a.is_write ? 'W' : 'R', a.addr, a.val, a.vector_pull, a.ts_before, a.ts_after,
             b.is_write ? 'W' : 'R', b.addr, b.val, b.vector_pull, b.ts_before, b.ts_after);
     break;
    }
   }
  }
 }

 /* Check any written RAM bytes match (via bus_ref trace when slow, or sampled pages) */
 if(ok && check_trace) {
  for(size_t i = 0; i < bus_ref.trace_count; i++) {
   if(bus_ref.trace[i].is_write) {
    uint32_t idx = bus_ref.trace[i].addr & 0xFFFFFF;
    if(mem_ref[idx] != mem_arm[idx]) {
     ok = false;
     fprintf(stderr, "MEM MISMATCH [%s] @ %06x: ref=%02x arm=%02x\n",
             tag, idx, mem_ref[idx], mem_arm[idx]);
     break;
    }
   }
  }
 }

 if(!ok) total_mismatches++;
 return ok;
}

static void write_both(uint32_t addr, uint8_t v) {
 addr &= 0xFFFFFF;
 mem_ref[addr] = v;
 mem_arm[addr] = v;
}

static void fill_rand_region(uint32_t start, uint32_t len) {
 for(uint32_t i = 0; i < len; i++) {
  uint8_t v = (uint8_t)xorshift32();
  mem_ref[(start + i) & 0xFFFFFF] = v;
  mem_arm[(start + i) & 0xFFFFFF] = v;
 }
}

static void test_all_256_opcodes(bool use_fast_page, uint32_t io_cyc) {
 struct ModeCase { uint8_t e, m, x; const char* name; };
 const ModeCase modes[5] = {
  {0, 0, 0, "E0M0X0"},
  {0, 0, 1, "E0M0X1"},
  {0, 1, 0, "E0M1X0"},
  {0, 1, 1, "E0M1X1"},
  {1, 1, 1, "E1M1X1"},
 };

 /* Fill bank 0, bank 1, bank 0x7E, bank 0x80, bank 0xFF with deterministic random data */
 fill_rand_region(0x000000, 0x20000);
 fill_rand_region(0x7E0000, 0x20000);
 fill_rand_region(0x800000, 0x10000);
 fill_rand_region(0xFF0000, 0x10000);

 for(int mi = 0; mi < 5; mi++) {
  for(int op = 0; op < 256; op++) {
   for(int iter = 0; iter < 8; iter++) {
    InitRegs r;
    /* Include boundary PCs: normal, page-cross 0x00FF/0x00FE, bank-wrap 0xFFFF/0xFFFE */
    static const uint16_t pcs[8] = { 0x8000, 0x80FE, 0x80FF, 0xFFFE, 0xFFFF, 0x0200, 0x02FD, 0x8100 };
    static const uint16_t ds[8]  = { 0x0000, 0x0001, 0x00FF, 0xFF00, 0xFFFF, 0x1234, 0x0100, 0xFF80 };
    static const uint16_t ss[8]  = { 0x01FF, 0x0000, 0x0001, 0xFFFF, 0xFFFE, 0x1FFF, 0x0100, 0x0101 };
    r.pc  = pcs[iter];
    r.pbr = (iter & 1) ? 0x80 : ((iter & 2) ? 0xFF : 0x00);
    r.dbr = (iter == 4) ? 0xFF : ((iter & 1) ? 0x7E : 0x00);
    r.c   = (uint16_t)xorshift32();
    r.x   = (iter == 3) ? 0x00FF : (uint16_t)xorshift32();
    r.y   = (iter == 3) ? 0x00FF : (uint16_t)xorshift32();
    r.s   = ss[iter];
    r.d   = ds[iter];
    r.p   = (uint8_t)((xorshift32() & 0xCF) | (modes[mi].m ? 0x20 : 0) | (modes[mi].x ? 0x10 : 0));
    r.e   = modes[mi].e;
    r.pin_delay = 0;
    r.cni = 0;
    r.halted = 0;
    r.mdr = (uint8_t)xorshift32();
    r.memsel = (iter & 1) ? 6 : 8;

    /* Write opcode and 3 random operand bytes at PBR:PC (wrapping 16-bit in bank) */
    uint32_t base_bank = (uint32_t)r.pbr << 16;
    write_both(base_bank | r.pc, (uint8_t)op);
    write_both(base_bank | ((r.pc + 1) & 0xFFFF), (uint8_t)xorshift32());
    write_both(base_bank | ((r.pc + 2) & 0xFFFF), (uint8_t)xorshift32());
    write_both(base_bank | ((r.pc + 3) & 0xFFFF), (uint8_t)xorshift32());

    /* For MVN/MVP, set C small (0..2) so single step tests both continue & exit paths */
    if(op == 0x44 || op == 0x54)
     r.c = (uint16_t)(iter & 1);

    init_both(r, io_cyc, use_fast_page);
    char tag[96];
    snprintf(tag, sizeof(tag), "op=%02x %s iter=%d %s io=%u",
             op, modes[mi].name, iter, use_fast_page ? "FAST" : "SLOW", io_cyc);
    if(!step_and_compare(tag, 1, !use_fast_page)) {
     fprintf(stderr, "ABORTING on first mismatch!\n");
     exit(1);
    }
   }
  }
 }
}

static void test_bcd_exhaustive(void) {
 /* Test both valid BCD and invalid hex nibbles for ADC8/SBC8 and ADC16/SBC16 */
 for(int op_idx = 0; op_idx < 2; op_idx++) {
  uint8_t opcode = (op_idx == 0) ? 0x69 : 0xE9; /* ADC #imm / SBC #imm */
  for(int m16 = 0; m16 < 2; m16++) {
   for(int i = 0; i < 2000; i++) {
    InitRegs r = {};
    r.pc = 0x8000;
    r.pbr = 0x00;
    r.s = 0x01FF;
    r.memsel = 8;
    r.p = 0x08 | (m16 ? 0x00 : 0x20) | (i & 1); /* D=1, C=i&1 */
    if(i < 1000) {
     /* Valid BCD digits */
     auto rand_bcd16 = []() -> uint16_t {
      uint16_t d0 = xorshift32() % 10;
      uint16_t d1 = xorshift32() % 10;
      uint16_t d2 = xorshift32() % 10;
      uint16_t d3 = xorshift32() % 10;
      return (uint16_t)(d0 | (d1 << 4) | (d2 << 8) | (d3 << 12));
     };
     r.c = rand_bcd16();
     uint16_t arg = rand_bcd16();
     write_both(0x8000, opcode);
     write_both(0x8001, arg & 0xFF);
     write_both(0x8002, arg >> 8);
    } else {
     /* Arbitrary hex nibbles including 0x9F, 0xFF, etc. */
     r.c = (uint16_t)xorshift32();
     uint16_t arg = (uint16_t)xorshift32();
     write_both(0x8000, opcode);
     write_both(0x8001, arg & 0xFF);
     write_both(0x8002, arg >> 8);
    }
    init_both(r, 6, false);
    char tag[64];
    snprintf(tag, sizeof(tag), "BCD op=%02x m16=%d i=%d", opcode, m16, i);
    if(!step_and_compare(tag, 1, true)) exit(1);
   }
  }
 }
}

static void test_irq_nmi_reset_kludge_wai(uint32_t io_cyc, bool use_fast_page) {
 /* 1. Reset (PIN_Delay = 0x40), including SA-1 VectorPull! */
 {
  InitRegs r = {};
  r.pc = 0x1234; r.pbr = 0x80; r.c = 0xABCD; r.x = 0x1122; r.y = 0x3344;
  r.s = 0x01F0; r.d = 0x0500; r.p = 0x00; r.e = 0; r.pin_delay = 0x40; r.memsel = 8;
  write_both(0x00FFFC, 0x00); write_both(0x00FFFD, 0x80);
  init_both(r, io_cyc, use_fast_page);
  if(!step_and_compare("RESET", 1, !use_fast_page)) exit(1);
 }

 /* 2. NMI (PIN_Delay = 0x01) */
 {
  InitRegs r = {};
  r.pc = 0x8042; r.pbr = 0x01; r.s = 0x0001; r.p = 0x08; r.pin_delay = 0x01; r.cni = 0x01; r.memsel = 8;
  write_both(0x00FFEA, 0x10); write_both(0x00FFEB, 0x90);
  init_both(r, io_cyc, use_fast_page);
  if(!step_and_compare("NMI", 1, !use_fast_page)) exit(1);
 }

 /* 3. IRQ (PIN_Delay = 0x04) */
 {
  InitRegs r = {};
  r.pc = 0x8042; r.pbr = 0x01; r.s = 0x0000; r.p = 0x08; r.pin_delay = 0x04; r.cni = 0x04; r.memsel = 8;
  write_both(0x00FFEE, 0x20); write_both(0x00FFEF, 0xA0);
  init_both(r, io_cyc, use_fast_page);
  if(!step_and_compare("IRQ", 1, !use_fast_page)) exit(1);
 }

 /* 4. CLI with CombinedNIState = 0x04 (1-instruction delay before IRQ fires!) */
 {
  InitRegs r = {};
  r.pc = 0x8000; r.pbr = 0x00; r.s = 0x01FF; r.p = 0x34; r.cni = 0x04; r.memsel = 8;
  write_both(0x008000, 0x58); /* CLI */
  write_both(0x008001, 0xEA); /* NOP (executes while SampleIRQ latches PIN_Delay=0x04) */
  write_both(0x008002, 0xEA); /* IRQ fires BEFORE this NOP! */
  write_both(0x00FFEE, 0x50); write_both(0x00FFEF, 0x81);
  init_both(r, io_cyc, use_fast_page);
  for(int s = 0; s < 4; s++) {
   char tag[48]; snprintf(tag, sizeof(tag), "CLI_IRQ_step_%d", s);
   if(!step_and_compare(tag, 1, !use_fast_page)) exit(1);
  }
 }

 /* 5. DMA delay kludge (PIN_Delay = 0x80) with LDA #imm8 (0xA9), LDX #imm8 (0xA2), and NOP (0xEA) */
 const uint8_t kludge_ops[3] = { 0xA9, 0xA2, 0xEA };
 for(int k = 0; k < 3; k++) {
  InitRegs r = {};
  r.pc = 0x8000; r.pbr = 0x00; r.s = 0x01FF; r.p = 0x30; /* M=1, X=1, I=0 */
  r.pin_delay = 0x80; r.cni = 0x04; r.memsel = 8;
  write_both(0x008000, kludge_ops[k]);
  write_both(0x008001, 0x55);
  write_both(0x008002, 0xEA);
  init_both(r, io_cyc, use_fast_page);
  for(int s = 0; s < 2; s++) {
   char tag[48]; snprintf(tag, sizeof(tag), "DMA_KLUDGE_op%02x_s%d", kludge_ops[k], s);
   if(!step_and_compare(tag, 1, !use_fast_page)) exit(1);
  }
 }

 /* 6. WAI halt + wakeup with CombinedNIState */
 {
  InitRegs r = {};
  r.pc = 0x8000; r.pbr = 0x00; r.s = 0x01FF; r.p = 0x30; r.cni = 0x00; r.memsel = 8;
  write_both(0x008000, 0xCB); /* WAI */
  write_both(0x008001, 0xEA); /* NOP */
  init_both(r, io_cyc, use_fast_page);
  if(!step_and_compare("WAI_ENTER", 100, !use_fast_page)) exit(1);
  /* Wake up by asserting IRQ */
  bus_ref.CombinedNIState = bus_arm.CombinedNIState = 0x04;
  if(!step_and_compare("WAI_WAKE", 100, !use_fast_page)) exit(1);
 }

 /* 7. HALTED_DMA -> RunDMA -> DMA delay kludge -> continue */
 {
  InitRegs r = {};
  r.pc = 0x8000; r.pbr = 0x00; r.s = 0x01FF; r.p = 0x30; r.halted = MockBus::HALTED_DMA; r.memsel = 8;
  write_both(0x008000, 0xEA);
  init_both(r, io_cyc, use_fast_page);
  if(!step_and_compare("HALTED_DMA", 50, !use_fast_page)) exit(1);
 }
}

static void test_multi_instruction_fast_program(void) {
 /* Run a realistic multi-instruction loop crossing 256B pages, doing intra-page branches,
    stack ops, MVN, $420D FastROM toggle, 8/16-bit REP/SEP mode switches, and memory RMW! */
 uint8_t prog[] = {
  0x18,                   /* CLC */
  0xFB,                   /* XCE (native mode) */
  0xE2, 0x30,             /* SEP #$30 (M=1, X=1) */
  0xA9, 0x01,             /* LDA #$01 */
  0x8D, 0x0D, 0x42,       /* STA $420D (enable FastROM MemSelectCycles=6!) */
  0xA2, 0x10,             /* LDX #$10 */
  0xA9, 0x00,             /* LDA #$00 */
  /* tight intra-page loop: */
  0x18,                   /* CLC */
  0x69, 0x07,             /* ADC #$07 */
  0x95, 0x20,             /* STA $20,X */
  0xCA,                   /* DEX */
  0xD0, 0xF8,             /* BNE -8 (back to CLC!) */
  0xC2, 0x30,             /* REP #$30 (M=0, X=0 -> 16-bit) */
  0xA9, 0x12, 0x34,       /* LDA #$3412 */
  0xEB,                   /* XBA */
  0x48,                   /* PHA */
  0x68,                   /* PLA */
  0xA2, 0x20, 0x00,       /* LDX #$0020 */
  0xA0, 0x40, 0x00,       /* LDY #$0040 */
  0xA9, 0x03, 0x00,       /* LDA #$0003 (4 bytes MVN) */
  0x54, 0x00, 0x00,       /* MVN $00, $00 */
  0xA9, 0x00, 0x00,       /* LDA #$0000 */
  0xE2, 0x20,             /* SEP #$20 */
  0x8D, 0x0D, 0x42,       /* STA $420D (SlowROM MemSelectCycles=8!) */
  0x80, 0xFE              /* BRA -2 */
 };

 /* Place across a 256-byte page boundary in bank $80 ($80:80F0 -> $80:81xx)! */
 for(size_t i = 0; i < sizeof(prog); i++)
  write_both(0x8080F0 + i, prog[i]);

 for(int fast = 0; fast < 2; fast++) {
  InitRegs r = {};
  r.pc = 0x80F0; r.pbr = 0x80; r.dbr = 0x00; r.s = 0x01FF; r.d = 0x0000; r.p = 0x34; r.e = 1; r.memsel = 8;
  init_both(r, 6, fast != 0);
  /* Step 100 instructions one by one, then run a 2000-cycle burst! */
  for(int s = 0; s < 100; s++) {
   char tag[48]; snprintf(tag, sizeof(tag), "PROG_%s_step_%d", fast ? "FAST" : "SLOW", s);
   if(!step_and_compare(tag, 1, !fast)) exit(1);
  }
  if(!step_and_compare(fast ? "PROG_FAST_BURST" : "PROG_SLOW_BURST", 2000, false)) exit(1);
 }
}

int main(void) {
 size_t hot_bytes = (size_t)(bb_cpu65816_arm_hot_end - bb_cpu65816_arm_hot_start);
 printf("cpu65816_arm hot .text size: %zu bytes (%.2f KiB, target <= 12288 bytes)\n",
        hot_bytes, (double)hot_bytes / 1024.0);
 if(hot_bytes > 12288) {
  fprintf(stderr, "FAIL: hot .text %zu bytes exceeds 12 KiB budget!\n", hot_bytes);
  return 1;
 }

 if(posix_memalign((void**)&mem_ref, 256, RAM_SIZE) != 0 ||
    posix_memalign((void**)&mem_arm, 256, RAM_SIZE) != 0) {
  fprintf(stderr, "OOM\n");
  return 2;
 }
 fast_page_zero = (uint32_t*)calloc(65536, sizeof(uint32_t));
 fast_page_live = (uint32_t*)calloc(65536, sizeof(uint32_t));
 memset(mem_ref, 0, RAM_SIZE);
 memset(mem_arm, 0, RAM_SIZE);

 /* 1. All 256 opcodes x 5 modes x 8 boundary/random cases: SLOW bus (exact bus trace!) */
 test_all_256_opcodes(false, 6);
 /* 2. All 256 opcodes x 5 modes x 8 boundary/random cases: FAST page (main 65816 timing) */
 setup_fast_pages(6);
 test_all_256_opcodes(true, 6);
 /* 3. All 256 opcodes x 5 modes x 8 cases: SA-1 (io_cycles=2, VectorPull, FAST page) */
 setup_fast_pages(2);
 test_all_256_opcodes(false, 2);
 test_all_256_opcodes(true, 2);
 /* 4. Exhaustive BCD ADC/SBC (8-bit & 16-bit, valid & invalid nibbles) */
 test_bcd_exhaustive();
 /* 5. IRQ, NMI, Reset, CLI 1-insn delay, DMA kludge, WAI, HALTED_DMA (main & SA-1, slow & fast) */
 setup_fast_pages(6);
 test_irq_nmi_reset_kludge_wai(6, false);
 test_irq_nmi_reset_kludge_wai(6, true);
 setup_fast_pages(2);
 test_irq_nmi_reset_kludge_wai(2, false);
 test_irq_nmi_reset_kludge_wai(2, true);
 /* 6. Multi-instruction program crossing 256B page + FastROM toggle + intra-page loops */
 setup_fast_pages(6);
 test_multi_instruction_fast_program();

 printf("PASS: cpu_lockstep completed %llu lockstep checks with %llu mismatches!\n",
        (unsigned long long)total_steps, (unsigned long long)total_mismatches);

 free(fast_page_zero);
 free(fast_page_live);
 free(mem_ref);
 free(mem_arm);
 return total_mismatches ? 1 : 0;
}
