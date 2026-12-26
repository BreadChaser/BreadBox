/******************************************************************************/
/* Mednafen Fast SNES Emulation Module                                        */
/******************************************************************************/
/* cpu_hlif.inc:
**  Copyright (C) 2015-2019 Mednafen Team
**
** This program is free software; you can redistribute it and/or
** modify it under the terms of the GNU General Public License
** as published by the Free Software Foundation; either version 2
** of the License, or (at your option) any later version.
**
** This program is distributed in the hope that it will be useful,
** but WITHOUT ANY WARRANTY; without even the implied warranty of
** MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
** GNU General Public License for more details.
**
** You should have received a copy of the GNU General Public License
** along with this program; if not, write to the Free Software Foundation, Inc.,
** 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
*/

//static bool popread = false;

INLINE void Core65816::IO(void)
{
 cpum->CPU_IO();
}

INLINE void Core65816::Instr_STP(void)
{
 SNES_DBG("[CPU] STP\n");
 cpum->halted |= CPU_Misc::HALTED_STP;

 if(cpum->timestamp < cpum->next_event_ts)
  cpum->timestamp = cpum->next_event_ts;
}

INLINE void Core65816::Instr_WAI(void)
{
 SampleIRQ();	// Important(to match games' expectations).

 if(!cpum->CombinedNIState)
 {
  cpum->halted |= CPU_Misc::HALTED_WAI;

  if(cpum->timestamp < cpum->next_event_ts)
   cpum->timestamp = cpum->next_event_ts;
 }
}

INLINE void Core65816::SampleIRQ(void)
{
 cpum->PIN_Delay = ((P ^ I_FLAG) | 0x01) & cpum->CombinedNIState;
}

INLINE void Core65816::BranchOccurred(unsigned iseq)
{
#ifdef SNES_DBG_ENABLE
 DBG_AddBranchTrace(PCPBR, iseq);
#endif
}

#include "Core65816.inc"

#if defined(__arm__) && !defined(__thumb__) && defined(BB_SNES_CPU_ARM) && BB_SNES_CPU_ARM && defined(BB_CPU65816_IO_CYCLES)
#include "cpu65816_arm_bridge.h"

static uint8_t bb_arm_slow_read(void* cpum_v, uint32_t addr)
{
 return static_cast<CPU_Misc*>(cpum_v)->CPU_Read(addr);
}

static void bb_arm_slow_write(void* cpum_v, uint32_t addr, uint8_t val)
{
 static_cast<CPU_Misc*>(cpum_v)->CPU_Write(addr, val);
}

static void bb_arm_run_dma(void* cpum_v)
{
 static_cast<CPU_Misc*>(cpum_v)->RunDMA();
}

static void bb_arm_event_handler(void* cpum_v)
{
 static_cast<CPU_Misc*>(cpum_v)->EventHandler();
}

void CPU_Run(void)
{
 CPU_Misc* const cpum = core.cpum;
 CPU65816ArmState st;
 st.pc_end_disp       = 0;
 st.pc_cyc            = 0;
 st.pc_delta          = 0;
 st.fast_page_tbl     = (uint32_t)(uintptr_t)cpum->FastPage;
 st.io_cycles         = BB_CPU65816_IO_CYCLES;
 st.next_event_cache  = 0;
 st.dispatch_tbl      = 0;
 st.mdr               = cpum->mdr;
 st.mem_select_cycles = cpum->MemSelectCycles;
 st.reserved0[0]      = 0;
 st.reserved0[1]      = 0;

 st.cpum              = cpum;
 st.timestamp_ptr     = &cpum->timestamp;
 st.next_event_ts_ptr = &cpum->next_event_ts;
 st.running_mask_ptr  = &cpum->running_mask;
 st.pin_delay_ptr     = &cpum->PIN_Delay;
 st.halted_ptr        = &cpum->halted;
 st.mdr_ptr           = &cpum->mdr;
 st.combined_ni_ptr   = &cpum->CombinedNIState;

 st.memsel_ptr        = &cpum->MemSelectCycles;
 st.vector_pull_ptr   = BB_CPU65816_VECTOR_PULL_PTR(cpum);
 st.slow_read         = bb_arm_slow_read;
 st.slow_write        = bb_arm_slow_write;
 st.run_dma           = bb_arm_run_dma;
 st.event_handler     = bb_arm_event_handler;

 st.reg_pc            = core.PC;
 st.reg_pbr           = core.PBR;
 st.reg_dbr           = (uint8_t)(core.DBRSL16 >> 16);
 st.reg_c             = core.C;
 st.reg_x             = core.X;
 st.reg_y             = core.Y;
 st.reg_s             = core.S;
 st.reg_d             = core.D;
 st.reg_p             = core.P;
 st.reg_e             = core.E ? 1 : 0;

 bb_cpu65816_arm_run(&st);

 core.PC              = st.reg_pc;
 core.PBR             = st.reg_pbr;
 core.DBRSL16         = (uint32_t)st.reg_dbr << 16;
 core.C               = st.reg_c;
 core.X               = st.reg_x;
 core.Y               = st.reg_y;
 core.S               = st.reg_s;
 core.D               = st.reg_d;
 core.P               = st.reg_p;
 core.E               = (st.reg_e != 0);
}
#else
void CPU_Run(void)
{
#ifdef HAVE_COMPUTED_GOTO
 const void* const LoopTable[4] =
 {
  &&Loop_0, &&Loop_1, &&Loop_2, &&Loop_3,
 };
 #define GOTO_MXLOOPTABLE() goto *LoopTable[(lc.P >> 4) & 0x3];
#else
 #define GOTO_MXLOOPTABLE() { switch((lc.P >> 4) & 0x3) { case 0: goto Loop_0; case 1: goto Loop_1; case 2: goto Loop_2; case 3: goto Loop_3; } }
#endif

 Core65816 lc = core;

 lc.cpum->running_mask = ~0U;
 GOTO_MXLOOPTABLE();

 #define CPULBMX Loop_0
 #define CPULBMTYPE	uint16
 #define CPULBXTYPE	uint16
 #include "cpu_loop_body.inc"
 #undef CPULBXTYPE
 #undef CPULBMTYPE
 #undef CPULBMX

 #define CPULBMX Loop_1
 #define CPULBMTYPE	uint16
 #define CPULBXTYPE	uint8
 #include "cpu_loop_body.inc"
 #undef CPULBXTYPE
 #undef CPULBMTYPE
 #undef CPULBMX

 #define CPULBMX Loop_2
 #define CPULBMTYPE	uint8
 #define CPULBXTYPE	uint16
 #include "cpu_loop_body.inc"
 #undef CPULBXTYPE
 #undef CPULBMTYPE
 #undef CPULBMX

 #define CPULBMX Loop_3
 #define CPULBMTYPE	uint8
 #define CPULBXTYPE	uint8
 #include "cpu_loop_body.inc"
 #undef CPULBXTYPE
 #undef CPULBMTYPE
 #undef CPULBMX


 ExitCat: ;
 core = lc;
}
#endif

void CPU_Reset(bool powering_up)
{
 CPU_Misc* const cpum = core.cpum;

 cpum->halted = 0;
 cpum->mdr = 0x00;

 cpum->CombinedNIState &= ~0x01;

 if(powering_up)
  core.Power();
 //
 cpum->PIN_Delay = 0x40; // Trigger reset
}

void CPU_Init(CPU_Misc* cpum)
{
 core.cpum = cpum;

 cpum->timestamp = 0;

 cpum->PIN_Delay = 0;
 cpum->PrevNMILineState = false;
 cpum->CombinedNIState = 0x00;
 cpum->MultiIRQState = 0x00;
 cpum->NMILineState = false;
 cpum->PrevNMILineState = false;
}

void CPU_StateAction(StateMem* sm, const unsigned load, const bool data_only, const char* sname, const char* sname_core)
{
 CPU_Misc* const cpum = core.cpum;

 if(load && load < 0x00102300)
 {
  SFORMAT BWCStateRegs[] = 
  {
   SFVARN(cpum->PIN_Delay, "PIN_Delay"),
   SFEND
  };
  MDFNSS_StateAction(sm, load, data_only, BWCStateRegs, sname_core);
 }
 //
 //
 //
 SFORMAT StateRegs[] =
 {
  SFVARN(cpum->PIN_Delay, "CPUM.PIN_Delay"),
  SFVARN(cpum->mdr, "CPUM.mdr"),
  SFVARN(cpum->halted, "CPUM.halted"),
  SFVARN(cpum->CombinedNIState, "CPUM.CombinedNIState"),
  SFVARN(cpum->NMILineState, "CPUM.NMILineState"),
  SFVARN(cpum->PrevNMILineState, "CPUM.PrevNMILineState"),
  SFVARN(cpum->MultiIRQState, "CPUM.MultiIRQState"),
  SFVARN(cpum->MemSelectCycles, "CPUM.MemSelectCycles"),
  SFEND
 };

 MDFNSS_StateAction(sm, load, data_only, StateRegs, sname);

 if(load && load < 0x00102300)
 {
  uint8 new_halted = 0;

  switch(cpum->halted)
  {
   case 1: new_halted = CPU_Misc::HALTED_WAI; break;
   case 2: new_halted = CPU_Misc::HALTED_STP; break;
   case 3: new_halted = CPU_Misc::HALTED_DMA; break;
  }
  cpum->halted = new_halted;
 }

 core.StateAction(sm, load, data_only, sname_core);
}
//
//
//
uint32 CPU_GetRegister(const unsigned id, char* const special, const uint32 special_len)
{
 return core.GetRegister(id, special, special_len);
}

void CPU_SetRegister(const unsigned id, const uint32 value)
{
 core.SetRegister(id, value);
}

