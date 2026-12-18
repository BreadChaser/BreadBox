/******************************************************************************/
/* Mednafen, Cheat Formats Decoding                                           */
/******************************************************************************/
/* snes.cpp:
**  Copyright (C) 2013-2016 Mednafen Team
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

#include <mednafen/mednafen.h>
#include <mednafen/mempatcher.h>

#include "snes.h"
#include "../../../../../include/breadbox/bb_snes_cheats.h"

namespace Mednafen
{

static bool DecodeSingle(const std::string& code, MemoryPatch* patch, bool game_genie)
{
 bb_snes_cheat_part part;
 if(!bb_snes_cheat_decode(code.data(), code.size(), game_genie, &part))
  throw MDFN_Error(0, _("Malformed SNES cheat code."));
 patch->addr = part.addr;
 patch->value = part.value;
 patch->length = 1;
 patch->type = part.substitute ? 'S' : 'R';
 return false;
}

static bool DecodeGG(const std::string& code, MemoryPatch* patch)
{
 return DecodeSingle(code, patch, true);
}

static bool DecodePAR(const std::string& code, MemoryPatch* patch)
{
 return DecodeSingle(code, patch, false);
}

const std::vector<CheatFormatStruct> CheatFormats_SNES =
{
 { "Game Genie", "", DecodeGG },
 { "Pro Action Replay", "", DecodePAR },
};

}
