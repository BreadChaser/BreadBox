#ifndef BB_PS1_CARD_OWNER_H
#define BB_PS1_CARD_OWNER_H

#include "save_convert.h"

/* Classify a raw card, including directory validation. Pass one or more
 * game serials from saveid (SLUS00594); SLUS-00594 also works. Outcomes
 * are BB_SC_PS1_HAS_THIS_GAME, BB_SC_PS1_ONLY_OTHER_GAMES,
 * BB_SC_PS1_NO_RECOGNIZABLE_SAVES and BB_SC_PS1_DAMAGED. */
bb_sc_status bb_sc_ps1_card_owner(const void *card, size_t card_bytes,
                                 const char *const *serials, size_t serial_count);

#endif
