#include "boxart_alias.h"
#include "resident_module.h"
#include "../../systems/gb/gb_boxart_aliases.inc"

#define GBA_BOX_ALIAS(i, name, picture) {name, picture},
static const boxart_alias official_aliases[] = {
#include "../../systems/gba/gba_boxart_aliases.inc"
};
#undef GBA_BOX_ALIAS

const char *mod_cover_alias_lookup(bb_cover_alias_system system, const char *name)
{
 switch (system) {
 case BB_COVER_ALIAS_GB: return boxart_alias_find(gb_aliases, sizeof gb_aliases / sizeof *gb_aliases, name);
 case BB_COVER_ALIAS_GBC: return boxart_alias_find(gbc_aliases, sizeof gbc_aliases / sizeof *gbc_aliases, name);
 case BB_COVER_ALIAS_GBA: return boxart_alias_find(official_aliases, sizeof official_aliases / sizeof *official_aliases, name);
 }
 return NULL;
}
