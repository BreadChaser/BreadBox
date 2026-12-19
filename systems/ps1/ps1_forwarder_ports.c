#include "../../core/libpcsxcore/cdriso.h"
#include "bb_forwarder_platform.h"
#include "cold_code.h"
#include "library.h"
#include "ps1_playlist.h"

BB_MENU_OBJECT_TEXT_CONST;

static const char *disc_path(int row, unsigned disc)
{
 const game_t *game = library_get(row);
 return game && game->ndiscs > 0 && game->ndiscs <= BB_FORWARDER_DISCS &&
        disc < (unsigned)game->ndiscs ? game->discs[disc] : NULL;
}

const bb_forwarder_ps1_io bb_forwarder_ps1_ports = {
 .disc_path = disc_path,
 .list_each = ps1_list_each,
 .disc_select = &cdrIsoMultidiskSelect,
 .disc_count = &cdrIsoMultidiskCount,
 .open = ISOopen,
 .close = ISOclose,
 .tracks = ISOgetTN,
 .track_time = ISOgetTD,
 .read_track = ISOreadTrack,
};
