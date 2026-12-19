#ifdef __arm__
#include <stddef.h>
#include "bb_forwarder_icon.h"
#include "covers_worker_io.h"

extern const bb_cover_worker_io *mod_cover_worker_io;
bool covers_worker_load_cover(cover_lane *, const game_t *, bool *retry, bool refresh,
                              bool cache_only, cover_t *, bool *fresh);

// The converter reads the shelf logo straight from the worker's record.
_Static_assert(sizeof(bb_forwarder_logo_cover) == sizeof(cover_t) &&
               offsetof(bb_forwarder_logo_cover, data) == offsetof(cover_t, data) &&
               offsetof(bb_forwarder_logo_cover, w) == offsetof(cover_t, w) &&
               offsetof(bb_forwarder_logo_cover, h) == offsetof(cover_t, h) &&
               offsetof(bb_forwarder_logo_cover, light) == offsetof(cover_t, brightness) &&
               offsetof(bb_forwarder_logo_cover, publisher) == offsetof(cover_t, publisher),
               "bb_forwarder_logo_cover must match cover_t");

bool mod_covers_forwarder_icon(int id, uint16_t icon[BB_FORWARDER_ICON_PIXELS],
                              bb_forwarder_icon_convert convert)
{
 const bb_cover_worker_io *io = mod_cover_worker_io;
 if (!io || !*io->covers_core)
  return false;

 cover_record scratch;
 if (!io->cover_game(id, &scratch))
  return false;
 cover_t cover = {0}, spine = {0};
 cover_lane lane;   // the cache-only logo lookup only writes it (confirmed_miss)
 bool retry, fresh = false;   // the logo lookup sets retry before anything reads it
 // Same release key, path and product code as Collection. A cached miss can set
 // confirmed_miss, so the lookup gets its own lane even offline. A failed lookup
 // leaves the record empty, which the converter reads as no logo.
 io->covers_spine_load(&lane, &scratch, true, &retry, &spine);
 bool front = covers_worker_load_cover(NULL, &scratch.game, &retry, false, true, &cover, &fresh);
 bool ok = convert(front ? (const uint16_t *)cover.data : NULL, cover.w, cover.h, icon,
                   (const bb_forwarder_logo_cover *)&spine);
 io->free(spine.data);
 io->covers_buf_free(cover.data);
 return ok;
}
#endif
