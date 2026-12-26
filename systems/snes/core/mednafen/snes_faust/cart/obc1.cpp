/******************************************************************************/
/* Mednafen Fast SNES Emulation Module                                        */
/******************************************************************************/
/* obc1.cpp:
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
#include "obc1.h"

#include <new>

namespace MDFN_IEN_SNES_FAUST
{

struct OBC1State
{
 uint16 baseptr;
 uint16 address;
 uint8 shift;
};

static OBC1State* OBC1 = nullptr;

static INLINE uint8 RAMRead(uint16 addr)
{
 return Cart.RAM[addr & 0x1FFF];
}

static INLINE void RAMWrite(uint16 addr, uint8 val)
{
 Cart.RAM[addr & 0x1FFF] = val;
}

static DEFREAD(OBC1_Read)
{
 if(MDFN_LIKELY(!DBG_InHLRead))
  CPUM.timestamp += MEMCYC_SLOW;

 const uint16 addr = A & 0x1FFF;
 if(MDFN_UNLIKELY((addr & 0x1FF8) == 0x1FF0))
 {
  switch(addr)
  {
   case 0x1FF0: return RAMRead(OBC1->baseptr + (OBC1->address << 2) + 0);
   case 0x1FF1: return RAMRead(OBC1->baseptr + (OBC1->address << 2) + 1);
   case 0x1FF2: return RAMRead(OBC1->baseptr + (OBC1->address << 2) + 2);
   case 0x1FF3: return RAMRead(OBC1->baseptr + (OBC1->address << 2) + 3);
   case 0x1FF4: return RAMRead(OBC1->baseptr + 0x200 + (OBC1->address >> 2));
   default: break;
  }
 }

 return RAMRead(addr);
}

static DEFWRITE(OBC1_Write)
{
 CPUM.timestamp += MEMCYC_SLOW;

 const uint16 addr = A & 0x1FFF;
 if(MDFN_UNLIKELY((addr & 0x1FF8) == 0x1FF0))
 {
  switch(addr)
  {
   case 0x1FF0: RAMWrite(OBC1->baseptr + (OBC1->address << 2) + 0, V); return;
   case 0x1FF1: RAMWrite(OBC1->baseptr + (OBC1->address << 2) + 1, V); return;
   case 0x1FF2: RAMWrite(OBC1->baseptr + (OBC1->address << 2) + 2, V); return;
   case 0x1FF3: RAMWrite(OBC1->baseptr + (OBC1->address << 2) + 3, V); return;
   case 0x1FF4:
   {
    const uint16 hi_addr = OBC1->baseptr + 0x200 + (OBC1->address >> 2);
    uint8 cur = RAMRead(hi_addr);
    cur = (uint8)((cur & ~(0x03U << OBC1->shift)) | ((V & 0x03U) << OBC1->shift));
    RAMWrite(hi_addr, cur);
    return;
   }
   case 0x1FF5:
    OBC1->baseptr = (V & 1) ? 0x1800 : 0x1C00;
    RAMWrite(addr, V);
    return;
   case 0x1FF6:
    OBC1->address = V & 0x7F;
    OBC1->shift = (uint8)((V & 3) << 1);
    RAMWrite(addr, V);
    return;
   case 0x1FF7:
    RAMWrite(addr, V);
    return;
  }
 }

 RAMWrite(addr, V);
}

static MDFN_COLD void SyncStatusFromRAM(void)
{
 const uint8 r5 = RAMRead(0x1FF5);
 const uint8 r6 = RAMRead(0x1FF6);
 OBC1->baseptr = (r5 & 1) ? 0x1800 : 0x1C00;
 OBC1->address = r6 & 0x7F;
 OBC1->shift = (uint8)((r6 & 3) << 1);
}

static MDFN_COLD void Reset(bool powering_up)
{
 (void)powering_up;
 SyncStatusFromRAM();
}

static MDFN_COLD void Kill(void)
{
 delete OBC1;
 OBC1 = nullptr;
}

static void StateAction(StateMem* sm, const unsigned load, const bool data_only)
{
 SFORMAT StateRegs[] =
 {
  SFVAR(OBC1->baseptr),
  SFVAR(OBC1->address),
  SFVAR(OBC1->shift),
  SFEND
 };

 MDFNSS_StateAction(sm, load, data_only, StateRegs, "OBC1");

 if(load)
 {
  OBC1->baseptr = (OBC1->baseptr == 0x1800) ? 0x1800 : 0x1C00;
  OBC1->address &= 0x7F;
  OBC1->shift &= 0x06;
 }
}

void CART_OBC1_Init(const int32 master_clock)
{
 (void)master_clock;

 delete OBC1;
 OBC1 = new (std::nothrow) OBC1State();
 if(!OBC1)
  throw MDFN_Error(0, _("Not enough memory for SNES OBC1 coprocessor."));
 memset(OBC1, 0, sizeof(*OBC1));
 Cart.Kill = Kill;

 // Map 8 KiB SRAM and OBC1 I/O ($7FF0-$7FF7) across $00-$3F and $80-$BF:$6000-$7FFF.
 // Set_A_Handlers clears any overlapping FastPage entries automatically.
 for(unsigned bank = 0x00; bank < 0x100; bank++)
 {
  if(bank <= 0x3F || (bank >= 0x80 && bank <= 0xBF))
   Set_A_Handlers((bank << 16) | 0x6000, (bank << 16) | 0x7FFF, OBC1_Read, OBC1_Write);
 }

 SyncStatusFromRAM();

 Cart.Reset = Reset;
 Cart.StateAction = StateAction;
}

}
