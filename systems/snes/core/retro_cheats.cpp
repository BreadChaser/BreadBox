/* Install whole cheat entries immediately before a core frame. GPL-2.0-or-later. */
#include <mednafen/mednafen.h>
#include "../../../include/breadbox/bb_snes_cheats.h"
#include "retro_cheats.h"

using namespace Mednafen;

static struct
{
 bb_snes_cheat_part parts[BB_SNES_CHEAT_PARTS];
 unsigned count;
} Cheats[BB_SNES_CHEATS_ON];

bool SNESCheatsChanged;

MDFN_COLD void SNESCheatsClear()
{
 for(auto& entry : Cheats)
  entry.count = 0;
 SNESCheatsChanged = false;
}

MDFN_COLD void SNESCheatsReset()
{
 SNESCheatsClear();
 SNESCheatsChanged = true;
}

MDFN_COLD void SNESCheatsSet(unsigned index, bool enabled, const char* code)
{
 if(index >= BB_SNES_CHEATS_ON)
  return;

 auto& entry = Cheats[index];
 entry.count = enabled ? bb_snes_cheat_parse(code, entry.parts) : 0;
 SNESCheatsChanged = true;
}

MDFN_COLD void SNESCheatsApply()
{
 SNESCheatsChanged = false;
 MDFNI_DelCheats();
 try
 {
  for(const auto& entry : Cheats)
   for(unsigned i = 0; i < entry.count; ++i)
   {
    const auto& part = entry.parts[i];
    MemoryPatch patch;
    patch.addr = part.addr;
    patch.value = part.value;
    patch.length = 1;
    patch.type = part.substitute ? 'S' : 'R';
    MDFNI_AddCheat(patch);
   }
 }
 catch(const std::bad_alloc&)
 {
  // Roll back a partial install without stopping the game or invalidating saves.
  MDFNI_DelCheats();
  MDFND_OutputNotice(MDFN_NOTICE_WARNING, "Not enough memory to apply SNES cheats.");
 }
}
