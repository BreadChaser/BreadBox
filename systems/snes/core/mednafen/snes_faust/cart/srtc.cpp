/******************************************************************************/
/* Mednafen Fast SNES Emulation Module                                        */
/******************************************************************************/
/* srtc.cpp:
**  Copyright (C) 2026 BreadBox Contributors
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

#include "common.h"
#include "srtc.h"

#include <new>

namespace MDFN_IEN_SNES_FAUST
{

enum : uint8
{
 SRTC_MODE_READ = 0,
 SRTC_MODE_WRITE = 1,
 SRTC_MODE_COMMAND = 2,
 SRTC_MODE_READY = 3
};

struct SRTCState
{
 uint8 mode;
 int8 index;
 uint8 regs[13];
 uint32 subsec_cyc;
 uint32 last_ts;
 uint32 sec_cycles;
};

static SRTCState* SRTC = nullptr;

static const uint8 DaysInMonth[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };

static bool IsLeapYear(unsigned year)
{
 return ((year % 4) == 0 && (year % 100) != 0) || ((year % 400) == 0);
}

// Sakamoto's formula: returns 0=Sunday .. 6=Saturday for Gregorian dates.
static uint8 CalculateWeekday(unsigned year, unsigned month, unsigned day)
{
 static const uint8 month_off[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
 if(year < 1000) year = 1000;
 if(month < 1) month = 1;
 if(month > 12) month = 12;
 if(day < 1) day = 1;
 if(day > 31) day = 31;
 if(month < 3) year -= 1;
 return (uint8)((year + year / 4 - year / 100 + year / 400 + month_off[month - 1] + day) % 7);
}

static void TickSecond(void)
{
 unsigned sec = (SRTC->regs[0] & 0x0F) + (SRTC->regs[1] & 0x0F) * 10U;
 unsigned min = (SRTC->regs[2] & 0x0F) + (SRTC->regs[3] & 0x0F) * 10U;
 unsigned hr  = (SRTC->regs[4] & 0x0F) + (SRTC->regs[5] & 0x0F) * 10U;
 unsigned day = (SRTC->regs[6] & 0x0F) + (SRTC->regs[7] & 0x0F) * 10U;
 unsigned mon = (SRTC->regs[8] & 0x0F);
 unsigned yr  = (SRTC->regs[9] & 0x0F) + (SRTC->regs[10] & 0x0F) * 10U + (SRTC->regs[11] & 0x0F) * 100U;
 unsigned wday = (SRTC->regs[12] & 0x0F) % 7U;

 sec++;
 if(sec >= 60)
 {
  sec = 0;
  min++;
  if(min >= 60)
  {
   min = 0;
   hr++;
   if(hr >= 24)
   {
    hr = 0;
    wday = (wday + 1) % 7U;

    const unsigned m_idx = (mon >= 1 && mon <= 12) ? (mon - 1) : 0;
    unsigned dim = DaysInMonth[m_idx];
    if(m_idx == 1 && IsLeapYear(1000 + yr))
     dim = 29;

    day++;
    if(day > dim)
    {
     day = 1;
     mon++;
     if(mon > 12)
     {
      mon = 1;
      yr = (yr + 1) % 1600U;
     }
    }
   }
  }
 }

 SRTC->regs[0]  = (uint8)(sec % 10U);
 SRTC->regs[1]  = (uint8)((sec / 10U) & 0x0F);
 SRTC->regs[2]  = (uint8)(min % 10U);
 SRTC->regs[3]  = (uint8)((min / 10U) & 0x0F);
 SRTC->regs[4]  = (uint8)(hr % 10U);
 SRTC->regs[5]  = (uint8)((hr / 10U) & 0x0F);
 SRTC->regs[6]  = (uint8)(day % 10U);
 SRTC->regs[7]  = (uint8)((day / 10U) & 0x0F);
 SRTC->regs[8]  = (uint8)(mon & 0x0F);
 SRTC->regs[9]  = (uint8)(yr % 10U);
 SRTC->regs[10] = (uint8)((yr / 10U) % 10U);
 SRTC->regs[11] = (uint8)((yr / 100U) & 0x0F);
 SRTC->regs[12] = (uint8)(wday % 7U);
}

static NO_INLINE void Update(uint32 master_timestamp)
{
 const int32 delta = (int32)(master_timestamp - SRTC->last_ts);
 if(delta <= 0)
  return;

 SRTC->last_ts = master_timestamp;
 SRTC->subsec_cyc += (uint32)delta;
 while(SRTC->subsec_cyc >= SRTC->sec_cycles)
 {
  SRTC->subsec_cyc -= SRTC->sec_cycles;
  TickSecond();
 }
}

static DEFREAD(SRTC_Read)
{
 if(MDFN_UNLIKELY(DBG_InHLRead))
 {
  if(SRTC->mode != SRTC_MODE_READ)
   return 0x00;
  if(SRTC->index < 0 || SRTC->index > 12)
   return 0x0F;
  return SRTC->regs[SRTC->index] & 0x0F;
 }

 CPUM.timestamp += MEMCYC_FAST;
 Update(CPUM.timestamp);

 if(SRTC->mode != SRTC_MODE_READ)
  return 0x00;

 if(SRTC->index < 0)
 {
  SRTC->index = 0;
  return 0x0F;
 }
 if(SRTC->index > 12)
 {
  SRTC->index = -1;
  return 0x0F;
 }

 return SRTC->regs[SRTC->index++] & 0x0F;
}

static DEFWRITE(SRTC_Write)
{
 CPUM.timestamp += MEMCYC_FAST;
 Update(CPUM.timestamp);

 const uint8 data = V & 0x0F;

 if(data == 0x0D)
 {
  SRTC->mode = SRTC_MODE_READ;
  SRTC->index = -1;
  return;
 }

 if(data == 0x0E)
 {
  SRTC->mode = SRTC_MODE_COMMAND;
  return;
 }

 if(data == 0x0F)
  return;

 if(SRTC->mode == SRTC_MODE_COMMAND)
 {
  if(data == 0x00)
  {
   SRTC->mode = SRTC_MODE_WRITE;
   SRTC->index = 0;
  }
  else if(data == 0x04)
  {
   SRTC->mode = SRTC_MODE_READY;
   SRTC->index = -1;
   memset(SRTC->regs, 0, sizeof(SRTC->regs));
   SRTC->subsec_cyc = 0;
  }
  else
  {
   SRTC->mode = SRTC_MODE_READY;
  }
  return;
 }

 if(SRTC->mode == SRTC_MODE_WRITE)
 {
  if(SRTC->index >= 0 && SRTC->index < 12)
  {
   SRTC->regs[SRTC->index++] = data;
   if(SRTC->index == 12)
   {
    const unsigned day = SRTC->regs[6] + SRTC->regs[7] * 10U;
    const unsigned mon = SRTC->regs[8];
    const unsigned yr  = 1000U + SRTC->regs[9] + SRTC->regs[10] * 10U + SRTC->regs[11] * 100U;
    SRTC->regs[12] = CalculateWeekday(yr, mon, day);
    SRTC->subsec_cyc = 0;
    SRTC->index = 13;
   }
  }
 }
}

static void AdjustTS(int32 delta)
{
 SRTC->last_ts += (uint32)delta;
}

static uint32 EventHandler(uint32 timestamp)
{
 Update(timestamp);
 return SNES_EVENT_MAXTS;
}

static MDFN_COLD void Reset(bool powering_up)
{
 SRTC->mode = SRTC_MODE_READ;
 SRTC->index = -1;
 SRTC->last_ts = 0;

 if(powering_up)
 {
  // Deterministic power-on epoch: 1996-01-01 00:00:00 (Monday).
  SRTC->regs[0]  = 0; // sec lo
  SRTC->regs[1]  = 0; // sec hi
  SRTC->regs[2]  = 0; // min lo
  SRTC->regs[3]  = 0; // min hi
  SRTC->regs[4]  = 0; // hour lo
  SRTC->regs[5]  = 0; // hour hi
  SRTC->regs[6]  = 1; // day lo
  SRTC->regs[7]  = 0; // day hi
  SRTC->regs[8]  = 1; // month (Jan)
  SRTC->regs[9]  = 6; // year ones
  SRTC->regs[10] = 9; // year tens
  SRTC->regs[11] = 9; // century (9 = 19xx)
  SRTC->regs[12] = CalculateWeekday(1996, 1, 1);
  SRTC->subsec_cyc = 0;
 }
}

static MDFN_COLD void Kill(void)
{
 delete SRTC;
 SRTC = nullptr;
}

static void StateAction(StateMem* sm, const unsigned load, const bool data_only)
{
 SFORMAT StateRegs[] =
 {
  SFVAR(SRTC->mode),
  SFVAR(SRTC->index),
  SFVAR(SRTC->regs),
  SFVAR(SRTC->subsec_cyc),
  SFVAR(SRTC->last_ts),
  SFEND
 };

 MDFNSS_StateAction(sm, load, data_only, StateRegs, "SRTC");

 if(load)
 {
  if(SRTC->mode > SRTC_MODE_READY)
   SRTC->mode = SRTC_MODE_READ;
  if(SRTC->index < -1)
   SRTC->index = -1;
  else if(SRTC->index > 13)
   SRTC->index = 13;
  for(unsigned i = 0; i < 13; i++)
   SRTC->regs[i] &= 0x0F;
  if(SRTC->subsec_cyc >= SRTC->sec_cycles)
   SRTC->subsec_cyc %= SRTC->sec_cycles;
 }
}

void CART_SRTC_Init(const int32 master_clock)
{
 delete SRTC;
 SRTC = new (std::nothrow) SRTCState();
 if(!SRTC)
  throw MDFN_Error(0, _("Not enough memory for SNES S-RTC coprocessor."));
 memset(SRTC, 0, sizeof(*SRTC));
 SRTC->sec_cycles = (master_clock > 0) ? (uint32)master_clock : 21477273U;
 Cart.Kill = Kill;

 // Map S-RTC I/O at $2800 (R) and $2801 (W) in banks $00-$3F and $80-$BF.
 // Set_A_Handlers clears any overlapping FastPage entries automatically.
 for(unsigned bank = 0x00; bank < 0x100; bank++)
 {
  if(bank <= 0x3F || (bank >= 0x80 && bank <= 0xBF))
  {
   Set_A_Handlers((bank << 16) | 0x2800, SRTC_Read, OBWrite_FAST);
   Set_A_Handlers((bank << 16) | 0x2801, OBRead_FAST, SRTC_Write);
  }
 }

 Reset(true);

 Cart.AdjustTS = AdjustTS;
 Cart.EventHandler = EventHandler;
 Cart.Reset = Reset;
 Cart.StateAction = StateAction;
}

}
