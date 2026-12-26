/*
 * Bit-exact per-instruction lockstep proof: C++ spc700.inc vs ARMv6K apu_spc700_arm.S.
 * Verifies all 256 SPC700 opcodes (MUL, DIV, DAA, DAS, XCN, TSET1/TCLR1, MOV1/OR1/AND1/EOR1/NOT1,
 * ADDW/SUBW/CMPW/MOVW/INCW/DECW, DBNZ, CBNE, BBS/BBC, TCALL/PCALL, BRK/RETI, SLEEP/STOP,
 * MOV dp,dp $F4-$F7 Halted=2 deferral, MMIO $F0-$FF, timers, IPL ROM toggle, and batched DSP
 * with echo-buffer writes) with 0 mismatches.
 *
 * GPL-2.0-or-later.
 */

#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Minimal Mednafen shim for compiling spc700.inc standalone */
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

struct StateMem {};
struct SFORMAT { int dummy; };
#define SFVAR(x) {0}
#define SFEND {0}
static inline void MDFNSS_StateAction(StateMem*, unsigned, bool, const SFORMAT*, const char*) {}

#include "../../systems/snes/core/mednafen/snes_faust/apu_spc700_arm_bridge.h"

static constexpr size_t MAX_TRACE = 128;

struct BusEvent {
 uint16_t addr;
 uint8_t  val;
 uint8_t  is_write;
 uint32_t cyc;
};

struct MockAPU {
 uint8_t  APURAM[65536];
 uint8_t  IPL[64];
 uint8_t  IOFromSPC700[4];
 uint8_t  IOToSPC700[4];
 uint8_t  Control;
 uint8_t  WizardRAM[2];
 uint8_t  DSPAddr;
 uint8_t  DSPRegs[128];

 uint32_t T01PreDiv;
 uint8_t  TTARGET[3];
 uint8_t  TCOUNT[3];
 uint8_t  TOUT[3];

 uint32_t total_cycles;
 uint8_t  dsp_phase;
 uint8_t  echo_write_disable;
 uint16_t echo_write_addr;
 bool     strict_trace;

 size_t   trace_count;
 BusEvent trace[MAX_TRACE];

 void tick_timer(unsigned which) {
  if(Control & (1U << which)) {
   TCOUNT[which]++;
   if(TCOUNT[which] == TTARGET[which]) {
    TCOUNT[which] = 0;
    TOUT[which] = (TOUT[which] + 1) & 0xF;
   }
  }
 }

 void step_dsp_1(void) {
  uint8_t ph = dsp_phase;
  if(ph == 0) {
   T01PreDiv--;
   if(!T01PreDiv) {
    T01PreDiv = 4;
    tick_timer(0);
    tick_timer(1);
   }
   tick_timer(2);
  } else if(ph == 16) {
   tick_timer(2);
  } else if(ph == 28) {
   echo_write_disable = (DSPRegs[0x6C] & 0x20) ? 1 : 0;
  } else if(ph == 29) {
   if(!echo_write_disable) {
    APURAM[(uint16_t)(echo_write_addr + 0)] = (uint8_t)(total_cycles ^ 0xA5);
    APURAM[(uint16_t)(echo_write_addr + 1)] = (uint8_t)((total_cycles >> 3) ^ 0x5A);
   }
   echo_write_disable = (DSPRegs[0x6C] & 0x20) ? 1 : 0;
  } else if(ph == 30) {
   if(!echo_write_disable) {
    APURAM[(uint16_t)(echo_write_addr + 2)] = (uint8_t)(total_cycles ^ 0x3C);
    APURAM[(uint16_t)(echo_write_addr + 3)] = (uint8_t)((total_cycles >> 2) ^ 0xC3);
   }
   echo_write_addr = (uint16_t)((echo_write_addr + 4) & 0x07FF) | 0x4000;
  }
  dsp_phase = (ph + 1) & 31;
  total_cycles++;
 }

 int32_t max_read_pending(void) const {
  if(strict_trace)
   return 0;
  if((DSPRegs[0x6C] & 0x20) && echo_write_disable)
   return 0x3FFFFFFF;
  if(dsp_phase <= 29)
   return 29 - (int32_t)dsp_phase;
  if(dsp_phase == 30)
   return 0;
  return 30;
 }

 uint8_t mmio_read_only(uint16_t A) {
  uint8_t ret = 0;
  switch(A) {
   case 0xF2: ret = DSPAddr; break;
   case 0xF3: ret = DSPRegs[DSPAddr & 0x7F]; break;
   case 0xF4: case 0xF5: case 0xF6: case 0xF7:
    ret = IOToSPC700[A & 3]; break;
   case 0xF8: case 0xF9:
    ret = WizardRAM[A & 1]; break;
   case 0xFD: case 0xFE: case 0xFF:
    ret = TOUT[A - 0xFD];
    TOUT[A - 0xFD] = 0;
    break;
   default: break;
  }
  if(trace_count < MAX_TRACE)
   trace[trace_count++] = { A, ret, 0, total_cycles };
  return ret;
 }

 int32_t mmio_write_only(uint16_t A, uint8_t V) {
  switch(A) {
   case 0xF1:
    for(unsigned t = 0; t < 3; t++) {
     if((Control ^ V) & V & (1U << t)) {
      TCOUNT[t] = 0;
      TOUT[t] = 0;
     }
    }
    if(V & 0x10) IOToSPC700[0] = IOToSPC700[1] = 0;
    if(V & 0x20) IOToSPC700[2] = IOToSPC700[3] = 0;
    Control = V & 0x87;
    break;
   case 0xF2: DSPAddr = V; break;
   case 0xF3:
    if(DSPAddr < 0x80) DSPRegs[DSPAddr] = V;
    break;
   case 0xF4: case 0xF5: case 0xF6: case 0xF7:
    IOFromSPC700[A & 3] = V; break;
   case 0xF8: case 0xF9:
    WizardRAM[A & 1] = V; break;
   case 0xFA: case 0xFB: case 0xFC:
    TTARGET[A - 0xFA] = V; break;
   default: break;
  }
  if(trace_count < MAX_TRACE)
   trace[trace_count++] = { A, V, 1, total_cycles };
  return max_read_pending();
 }

 uint8_t ref_read(uint16_t A) {
  step_dsp_1();
  uint8_t ret = APURAM[A];
  if(A >= 0xFFC0) {
   if(Control & 0x80)
    ret = IPL[A - 0xFFC0];
  } else if(A >= 0x00F0 && A <= 0x00FF) {
   return mmio_read_only(A);
  }
  return ret;
 }

 void ref_write(uint16_t A, uint8_t V) {
  step_dsp_1();
  APURAM[A] = V;
  if(A >= 0x00F0 && A <= 0x00FF)
   mmio_write_only(A, V);
 }
};

/* ---- Reference C++ SPC700 in RefNS ---- */
namespace RefNS {
 static MockAPU* g_apu = nullptr;
 /* Expose private fields via #define private public strictly for lockstep inspection */
 #define BB_SNES_SPC700_CPP_REF 1
 #define private public
 #include "../../systems/snes/core/mednafen/snes_faust/spc700.inc"
 #undef private
 #undef BB_SNES_SPC700_CPP_REF

 static SPC700 cpu;
 static void (MDFN_FASTCALL *page_w[256])(uint16, uint8);
 static uint8 (MDFN_FASTCALL *page_r[256])(uint16);

 static uint8 MDFN_FASTCALL ref_rd(uint16 A) { return g_apu->ref_read(A); }
 static void MDFN_FASTCALL ref_wr(uint16 A, uint8 V) { g_apu->ref_write(A, V); }
 static void ref_io(void) { g_apu->step_dsp_1(); }

 static void init_tables(void) {
  for(unsigned i = 0; i < 256; i++) {
   page_r[i] = ref_rd;
   page_w[i] = ref_wr;
   SPC700_ReadMap[i] = page_r;
   SPC700_WriteMap[i] = page_w;
  }
  SPC700_IOHandler = ref_io;
 }
}

/* ---- ARMv6K Callbacks ---- */
static int32_t arm_dsp_flush(void* ctx, uint32_t cycles) {
 MockAPU* a = static_cast<MockAPU*>(ctx);
 for(uint32_t i = 0; i < cycles; i++)
  a->step_dsp_1();
 return a->max_read_pending();
}

static uint8_t arm_mmio_read(void* ctx, uint16_t addr) {
 return static_cast<MockAPU*>(ctx)->mmio_read_only(addr);
}

static int32_t arm_mmio_write(void* ctx, uint16_t addr, uint8_t val) {
 return static_cast<MockAPU*>(ctx)->mmio_write_only(addr, val);
}

static MockAPU apu_ref;
static MockAPU apu_arm;
static SPC700ArmState arm_st;

static uint64_t total_checks = 0;
static uint64_t total_mismatches = 0;

static uint32_t rng_state = 0x2468ACE1U;
static inline uint32_t xorshift32(void) {
 uint32_t x = rng_state;
 x ^= x << 13;
 x ^= x >> 17;
 x ^= x << 5;
 rng_state = x;
 return x;
}

struct InitState {
 uint16_t pc;
 uint8_t  a, x, y, sp, psw, halted;
 int32_t  opcode_saver;
 int32_t  cycle_counter;
 uint8_t  control;
 uint8_t  dsp_phase;
 uint8_t  echo_en;
};

static void fill_pattern_ram(MockAPU& a) {
 for(unsigned i = 0; i < 65536; i++)
  a.APURAM[i] = (uint8_t)((i * 37u + (i >> 8) * 13u + 0x5Au) & 0xFFu);
 for(unsigned i = 0; i < 64; i++)
  a.IPL[i] = (uint8_t)(0xC0u ^ (i * 7u));
}

static void init_both(const InitState& s, bool strict_trace) {
 memset(&apu_ref, 0, sizeof(apu_ref));
 memset(&apu_arm, 0, sizeof(apu_arm));
 fill_pattern_ram(apu_ref);
 memcpy(apu_arm.APURAM, apu_ref.APURAM, sizeof(apu_ref.APURAM));
 memcpy(apu_arm.IPL, apu_ref.IPL, sizeof(apu_ref.IPL));

 apu_ref.Control = apu_arm.Control = s.control;
 apu_ref.T01PreDiv = apu_arm.T01PreDiv = 4;
 apu_ref.TTARGET[0] = apu_arm.TTARGET[0] = 3;
 apu_ref.TTARGET[1] = apu_arm.TTARGET[1] = 5;
 apu_ref.TTARGET[2] = apu_arm.TTARGET[2] = 2;
 apu_ref.TOUT[0] = apu_arm.TOUT[0] = 0x07;
 apu_ref.TOUT[1] = apu_arm.TOUT[1] = 0x0B;
 apu_ref.TOUT[2] = apu_arm.TOUT[2] = 0x0D;
 for(int i = 0; i < 4; i++) {
  apu_ref.IOToSPC700[i] = apu_arm.IOToSPC700[i] = (uint8_t)(0x41 + i * 0x11);
  apu_ref.IOFromSPC700[i] = apu_arm.IOFromSPC700[i] = (uint8_t)(0x82 + i * 0x07);
 }
 apu_ref.WizardRAM[0] = apu_arm.WizardRAM[0] = 0xDE;
 apu_ref.WizardRAM[1] = apu_arm.WizardRAM[1] = 0xAD;
 apu_ref.DSPAddr = apu_arm.DSPAddr = 0x6C;
 apu_ref.DSPRegs[0x6C] = apu_arm.DSPRegs[0x6C] = s.echo_en ? 0x00 : 0x20;
 apu_ref.echo_write_disable = apu_arm.echo_write_disable = s.echo_en ? 0 : 1;
 apu_ref.echo_write_addr = apu_arm.echo_write_addr = 0x4000;
 apu_ref.dsp_phase = apu_arm.dsp_phase = s.dsp_phase & 31;
 apu_ref.strict_trace = apu_arm.strict_trace = strict_trace;

 RefNS::g_apu = &apu_ref;
 RefNS::cpu.Reset(true);
 RefNS::cpu.PC = s.pc;
 RefNS::cpu.A = s.a;
 RefNS::cpu.X = s.x;
 RefNS::cpu.Y = s.y;
 RefNS::cpu.SP = s.sp;
 RefNS::cpu.PSW = s.psw;
 RefNS::cpu.Halted = s.halted;
 RefNS::cpu.opcode_saver = s.opcode_saver;
 RefNS::cpu.cycle_counter = s.cycle_counter;

 memset(&arm_st, 0, sizeof(arm_st));
 arm_st.dispatch_tbl    = bb_spc700_arm_dispatch_tbl;
 arm_st.cycle_hacky_tbl = RefNS::CycleHackyTable;
 arm_st.apuram          = apu_arm.APURAM;
 arm_st.ipl             = apu_arm.IPL;
 arm_st.control_ptr     = &apu_arm.Control;
 arm_st.ctx             = &apu_arm;
 arm_st.dsp_flush       = arm_dsp_flush;
 arm_st.mmio_read       = arm_mmio_read;
 arm_st.mmio_write      = arm_mmio_write;
 arm_st.ipl_hle_step    = nullptr;
 arm_st.reg_pc          = s.pc;
 arm_st.reg_a           = s.a;
 arm_st.reg_x           = s.x;
 arm_st.reg_y           = s.y;
 arm_st.reg_sp          = s.sp;
 arm_st.reg_psw         = s.psw;
 arm_st.reg_halted      = s.halted;
 arm_st.opcode_saver    = s.opcode_saver;
 arm_st.cycle_counter   = s.cycle_counter;
}

static inline void write_both(uint16_t addr, uint8_t val) {
 apu_ref.APURAM[addr] = val;
 apu_arm.APURAM[addr] = val;
}

static bool run_and_compare(const char* tag, int32_t cycles) {
 total_checks++;
 apu_ref.trace_count = 0;
 apu_arm.trace_count = 0;

 RefNS::cpu.Run(cycles);

 arm_st.cycle_counter += cycles;
 arm_st.dsp_base_cyc = arm_st.cycle_counter;
 arm_st.dsp_read_limit = arm_st.cycle_counter - apu_arm.max_read_pending();
 bb_spc700_arm_run(&arm_st);

 bool ok = true;
 if(RefNS::cpu.PC != arm_st.reg_pc ||
    RefNS::cpu.A != arm_st.reg_a ||
    RefNS::cpu.X != arm_st.reg_x ||
    RefNS::cpu.Y != arm_st.reg_y ||
    RefNS::cpu.SP != arm_st.reg_sp ||
    RefNS::cpu.PSW != arm_st.reg_psw ||
    RefNS::cpu.Halted != arm_st.reg_halted ||
    RefNS::cpu.opcode_saver != arm_st.opcode_saver ||
    RefNS::cpu.cycle_counter != arm_st.cycle_counter) {
  fprintf(stderr,
          "MISMATCH [%s] regs:\n"
          "  REF: PC=%04x A=%02x X=%02x Y=%02x SP=%02x PSW=%02x H=%u saved=%d cyc=%d\n"
          "  ARM: PC=%04x A=%02x X=%02x Y=%02x SP=%02x PSW=%02x H=%u saved=%d cyc=%d\n",
          tag,
          RefNS::cpu.PC, RefNS::cpu.A, RefNS::cpu.X, RefNS::cpu.Y, RefNS::cpu.SP, RefNS::cpu.PSW,
          RefNS::cpu.Halted, RefNS::cpu.opcode_saver, RefNS::cpu.cycle_counter,
          arm_st.reg_pc, arm_st.reg_a, arm_st.reg_x, arm_st.reg_y, arm_st.reg_sp, arm_st.reg_psw,
          arm_st.reg_halted, arm_st.opcode_saver, arm_st.cycle_counter);
  ok = false;
 }

 if(apu_ref.total_cycles != apu_arm.total_cycles ||
    apu_ref.dsp_phase != apu_arm.dsp_phase ||
    apu_ref.Control != apu_arm.Control ||
    apu_ref.DSPAddr != apu_arm.DSPAddr ||
    apu_ref.T01PreDiv != apu_arm.T01PreDiv ||
    memcmp(apu_ref.TTARGET, apu_arm.TTARGET, 3) != 0 ||
    memcmp(apu_ref.TCOUNT, apu_arm.TCOUNT, 3) != 0 ||
    memcmp(apu_ref.TOUT, apu_arm.TOUT, 3) != 0 ||
    memcmp(apu_ref.IOFromSPC700, apu_arm.IOFromSPC700, 4) != 0 ||
    memcmp(apu_ref.IOToSPC700, apu_arm.IOToSPC700, 4) != 0 ||
    memcmp(apu_ref.WizardRAM, apu_arm.WizardRAM, 2) != 0 ||
    memcmp(apu_ref.DSPRegs, apu_arm.DSPRegs, 128) != 0) {
  fprintf(stderr,
          "MISMATCH [%s] APU/MMIO/timers: ref_cyc=%u arm_cyc=%u ref_ph=%u arm_ph=%u "
          "ref_ctrl=%02x arm_ctrl=%02x\n",
          tag, apu_ref.total_cycles, apu_arm.total_cycles,
          apu_ref.dsp_phase, apu_arm.dsp_phase, apu_ref.Control, apu_arm.Control);
  ok = false;
 }

 if(apu_ref.trace_count != apu_arm.trace_count ||
    memcmp(apu_ref.trace, apu_arm.trace, apu_ref.trace_count * sizeof(BusEvent)) != 0) {
  fprintf(stderr, "MISMATCH [%s] MMIO trace: ref_n=%zu arm_n=%zu\n",
          tag, apu_ref.trace_count, apu_arm.trace_count);
  ok = false;
 }

 if(memcmp(apu_ref.APURAM, apu_arm.APURAM, 65536) != 0) {
  for(unsigned i = 0; i < 65536; i++) {
   if(apu_ref.APURAM[i] != apu_arm.APURAM[i]) {
    fprintf(stderr, "MISMATCH [%s] APURAM[%04x]: ref=%02x arm=%02x\n",
            tag, i, apu_ref.APURAM[i], apu_arm.APURAM[i]);
    break;
   }
  }
  ok = false;
 }

 if(!ok) total_mismatches++;
 return ok;
}

static void test_all_256_opcodes(bool strict_trace, uint8_t echo_en) {
 static const uint8_t edge_vals[6] = { 0x00, 0x01, 0x7F, 0x80, 0x99, 0xFF };
 for(unsigned op = 0; op < 256; op++) {
  for(unsigned trial = 0; trial < 12; trial++) {
   InitState s = {};
   s.pc = (trial == 0) ? 0x0200 : ((trial == 1) ? 0xFFFE : (uint16_t)(0x0400 + (trial * 17)));
   s.a = (trial < 6) ? edge_vals[trial] : (uint8_t)xorshift32();
   s.x = (trial < 6) ? edge_vals[(trial + 2) % 6] : (uint8_t)xorshift32();
   s.y = (trial < 6) ? edge_vals[(trial + 4) % 6] : (uint8_t)xorshift32();
   s.sp = (trial == 0) ? 0x00 : ((trial == 1) ? 0xFF : (uint8_t)xorshift32());
   s.psw = (uint8_t)(((trial & 1) ? 0x20 : 0x00) | (xorshift32() & 0xDF));
   s.halted = 0;
   s.opcode_saver = -1;
   s.cycle_counter = 0;
   s.control = (trial & 2) ? 0x87 : 0x07;
   s.dsp_phase = (uint8_t)((trial * 7 + op) & 31);
   s.echo_en = echo_en;

   init_both(s, strict_trace);
   /* Avoid jumping into IPL when PC=0xFFFE and Control=0x87 unless testing IPL */
   if(s.pc >= 0xFFC0) {
    apu_ref.Control = apu_arm.Control = (trial & 4) ? 0x87 : 0x07;
   }
   write_both(s.pc, (uint8_t)op);
   uint8_t b1 = (trial == 2) ? 0xFF : ((trial == 3) ? 0xF4 : (uint8_t)xorshift32());
   uint8_t b2 = (trial == 2) ? 0xFF : ((trial == 3) ? 0xFD : (uint8_t)xorshift32());
   /* Keep mem-bit addresses exercising all 8 bit indices (0..7) */
   if((op & 0x0F) == 0x0A) {
    b2 = (uint8_t)((trial << 5) | (b2 & 0x1F));
   }
   write_both((uint16_t)(s.pc + 1), b1);
   write_both((uint16_t)(s.pc + 2), b2);
   /* Put a NOP after in case execution falls through */
   write_both((uint16_t)(s.pc + 3), 0x00);

   char tag[64];
   snprintf(tag, sizeof(tag), "OP_%02x_t%u_s%d_e%u", op, trial, strict_trace ? 1 : 0, echo_en);
   /* Run enough cycles to execute at least one full instruction (up to 12 cycles for DIV) */
   if(!run_and_compare(tag, 1 + (int32_t)(trial % 13)))
    exit(1);
  }
 }
}

static void test_bcd_and_div_exhaustive(void) {
 /* Exhaustive DAA (0xDF) and DAS (0xBE): all 256 A x 4 (C, H) = 2048 checks */
 const uint8_t bcd_ops[2] = { 0xDF, 0xBE };
 for(int oi = 0; oi < 2; oi++) {
  for(unsigned a = 0; a < 256; a++) {
   for(unsigned ch = 0; ch < 4; ch++) {
    InitState s = {};
    s.pc = 0x0300;
    s.a = (uint8_t)a;
    s.psw = (uint8_t)(((ch & 1) ? 0x01 : 0) | ((ch & 2) ? 0x08 : 0) | 0x44);
    s.opcode_saver = -1;
    init_both(s, false);
    write_both(0x0300, bcd_ops[oi]);
    char tag[48];
    snprintf(tag, sizeof(tag), "%s_A%02x_CH%u", oi ? "DAS" : "DAA", a, ch);
    if(!run_and_compare(tag, 3))
     exit(1);
   }
  }
 }

 /* DIV (0x9E) edge & sweep cases: X=0, Y>=X overflow, Y<X, nibble boundaries */
 static const uint8_t x_vals[] = { 0, 1, 2, 7, 15, 16, 17, 127, 128, 254, 255 };
 static const uint8_t y_vals[] = { 0, 1, 7, 15, 16, 127, 128, 254, 255 };
 static const uint8_t a_vals[] = { 0, 1, 0x55, 0x80, 0xFF };
 for(uint8_t xv : x_vals) {
  for(uint8_t yv : y_vals) {
   for(uint8_t av : a_vals) {
    InitState s = {};
    s.pc = 0x0300;
    s.a = av; s.x = xv; s.y = yv;
    s.psw = 0x55;
    s.opcode_saver = -1;
    init_both(s, false);
    write_both(0x0300, 0x9E);
    char tag[48];
    snprintf(tag, sizeof(tag), "DIV_%02x%02x_%02x", yv, av, xv);
    if(!run_and_compare(tag, 12))
     exit(1);
   }
  }
 }
}

static void test_mmio_ipl_halted2_and_timers(void) {
 /* 1. MOV dp, dp (0xFA) Halted=2 deferral into $00F4..$00F7 with P=0 vs P=1 */
 for(int pflag = 0; pflag < 2; pflag++) {
  for(uint8_t port = 0xF4; port <= 0xF7; port++) {
   InitState s = {};
   s.pc = 0x0400;
   s.psw = pflag ? 0x20 : 0x00;
   s.opcode_saver = -1;
   init_both(s, true);
   write_both(0x0400, 0xFA); /* MOV dp_dst, dp_src */
   write_both(0x0401, 0x20); /* src dp = $20 */
   write_both(0x0402, port); /* dst dp = $F4..$F7 */
   write_both(0x0403, 0x00); /* NOP */
   write_both((uint16_t)((pflag << 8) | 0x20), (uint8_t)(0xA0 + port));
   /* CycleHackyTable[0xFA] == 2: run 4 cycles -> fetch op(3), fetch src(2), read src(1), fetch dst(0 < 1!) -> Halted=2! */
   char tag[64];
   snprintf(tag, sizeof(tag), "MOV_DP_DP_P%d_port%02x_s1", pflag, port);
   if(!run_and_compare(tag, 4)) exit(1);
   snprintf(tag, sizeof(tag), "MOV_DP_DP_P%d_port%02x_s2", pflag, port);
   if(!run_and_compare(tag, 1)) exit(1);
   snprintf(tag, sizeof(tag), "MOV_DP_DP_P%d_port%02x_s3", pflag, port);
   if(!run_and_compare(tag, 5)) exit(1);
  }
 }

 /* 2. TSET1 / TCLR1 on $00FD (verifies extra dummy read clears TOUT[0]) */
 for(int is_tclr = 0; is_tclr < 2; is_tclr++) {
  InitState s = {};
  s.pc = 0x0400; s.a = 0x0F; s.opcode_saver = -1;
  init_both(s, true);
  write_both(0x0400, is_tclr ? 0x4E : 0x0E);
  write_both(0x0401, 0xFD);
  write_both(0x0402, 0x00);
  if(!run_and_compare(is_tclr ? "TCLR1_FD" : "TSET1_FD", 10)) exit(1);
 }

 /* 3. IPL ROM toggle ($F1 bit 7) + reading/fetching from $FFC0..$FFFF */
 {
  static const uint8_t prog[] = {
   0xE5, 0xC0, 0xFF,       /* MOV A, !$FFC0 (reads IPL[0] when Control.7=1) */
   0xC5, 0xC0, 0xFF,       /* MOV !$FFC0, A (writes underlying RAM!) */
   0x8F, 0x07, 0xF1,       /* MOV $F1, #$07 (disable IPL, enable timers 0..2) */
   0xE5, 0xC0, 0xFF,       /* MOV A, !$FFC0 (now reads APURAM[$FFC0]) */
   0x8F, 0xB7, 0xF1,       /* MOV $F1, #$B7 (re-enable IPL + clear ports 0..3!) */
   0xE4, 0xF4,             /* MOV A, $F4 (should be 0 after clear) */
   0xE5, 0xC1, 0xFF,       /* MOV A, !$FFC1 (reads IPL[1]) */
   0x2F, 0xFE              /* BRA -2 */
  };
  InitState s = {};
  s.pc = 0x0500; s.control = 0x80; s.opcode_saver = -1;
  init_both(s, true);
  for(size_t i = 0; i < sizeof(prog); i++)
   write_both((uint16_t)(0x0500 + i), prog[i]);
  for(int step = 0; step < 30; step++) {
   char tag[48]; snprintf(tag, sizeof(tag), "IPL_TOGGLE_%d", step);
   if(!run_and_compare(tag, 3)) exit(1);
  }
 }

 /* 4. Multi-instruction audio-like stress program with echo writes + timers + variable slices */
 {
  static const uint8_t prog[] = {
   0x8F, 0x6C, 0xF2,       /* MOV $F2, #$6C (DSP FLG) */
   0x8F, 0x00, 0xF3,       /* MOV $F3, #$00 (enable echo writes!) */
   0x8F, 0x07, 0xF1,       /* MOV $F1, #$07 (enable timers 0,1,2) */
   0xCD, 0x10,             /* MOV X, #$10 */
   0x8D, 0x08,             /* MOV Y, #$08 */
   /* loop at 0x060D: */
   0xE5, 0x00, 0x40,       /* MOV A, !$4000 (reads echo-written area!) */
   0x84, 0xFD,             /* ADC A, $FD (reads & clears timer 0!) */
   0xAF,                   /* MOV (X)+, A */
   0x3A, 0x20,             /* INCW $20 */
   0xBA, 0x20,             /* MOVW YA, $20 */
   0x7A, 0x22,             /* ADDW YA, $22 */
   0xDA, 0x22,             /* MOVW $22, YA */
   0xCF,                   /* MUL YA */
   0x9F,                   /* XCN A */
   0x02, 0x30,             /* SET1 $30.0 */
   0x12, 0x30,             /* CLR1 $30.0 */
   0xE4, 0xF4,             /* MOV A, $F4 */
   0xC4, 0xF5,             /* MOV $F5, A */
   0xFE, 0xE5,             /* DBNZ Y, loop */
   0x8F, 0x20, 0xF3,       /* MOV $F3, #$20 (disable echo writes) */
   0x2F, 0xCE              /* BRA back to start */
  };
  for(int strict = 0; strict < 2; strict++) {
   InitState s = {};
   s.pc = 0x0600; s.sp = 0xEF; s.control = 0x80; s.opcode_saver = -1; s.echo_en = 1;
   init_both(s, strict != 0);
   for(size_t i = 0; i < sizeof(prog); i++)
    write_both((uint16_t)(0x0600 + i), prog[i]);
   static const int32_t slices[] = { 1, 2, 3, 5, 7, 13, 19, 31, 32, 33, 64, 127, 256 };
   for(int iter = 0; iter < 60; iter++) {
    int32_t cyc = slices[iter % (int)(sizeof(slices) / sizeof(slices[0]))];
    char tag[64];
    snprintf(tag, sizeof(tag), "STRESS_s%d_i%d_c%d", strict, iter, cyc);
    if(!run_and_compare(tag, cyc)) exit(1);
   }
  }
 }
}

int main(void) {
 size_t hot_bytes = (size_t)(bb_spc700_arm_hot_end - bb_spc700_arm_hot_start);
 printf("apu_spc700_arm hot .text size: %zu bytes (%.2f KiB, target <= 4608 bytes)\n",
        hot_bytes, (double)hot_bytes / 1024.0);
 if(hot_bytes > 4608) {
  fprintf(stderr, "FAIL: hot .text %zu bytes exceeds 4.5 KiB budget!\n", hot_bytes);
  return 1;
 }

 RefNS::init_tables();

 /* 1. All 256 opcodes x 12 trials in strict cycle-by-cycle mode (echo off & on) */
 test_all_256_opcodes(true, 0);
 test_all_256_opcodes(true, 1);
 /* 2. All 256 opcodes x 12 trials in batched DSP mode (echo off & on) */
 test_all_256_opcodes(false, 0);
 test_all_256_opcodes(false, 1);
 /* 3. Exhaustive DAA/DAS (2048 checks) + DIV sweep (495 checks) */
 test_bcd_and_div_exhaustive();
 /* 4. MOV dp,dp Halted=2 deferral, TSET1/TCLR1 dummy read, IPL toggle, timers, echo stress */
 test_mmio_ipl_halted2_and_timers();

 printf("PASS: spc700_lockstep completed %llu lockstep checks with %llu mismatches!\n",
        (unsigned long long)total_checks, (unsigned long long)total_mismatches);
 return total_mismatches ? 1 : 0;
}
