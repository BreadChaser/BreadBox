/* The Continue point's picture warning on the Pause card (Game Boy builds, BB_PICTURE_LOSS_KEEP). GPL-2.0-or-later. */
#ifndef BB_PAUSE_WARNING_H
#define BB_PAUSE_WARNING_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "bb_save.h"

/* The warning is on the card now: its text, not yet expired. */
static inline bool bb_pause_warning_up(const char *notice, uint64_t now, uint64_t until)
{
 return !strcmp(notice, BB_NOTICE_NO_PICTURE) && now < until;
}

/* After a one-tap postcard saved: the warning belongs to the Continue point, so it stays when it was up before,
 * or when this postcard lost its own picture (its text is the notice now); otherwise the postcard's "Saved" line
 * is cleared as always. */
static inline bool bb_pause_warning_stays(bool was_up, const char *notice_after)
{
 return was_up || !strcmp(notice_after, BB_NOTICE_NO_PICTURE);
}

#endif
