#include <string.h>
#include <strings.h>

#include "bb_forwarder_identity.h"
#include "ps1_playlist.h"

// Borrow the core's image reader only while no game is open.
#ifdef BB_FORWARDER_OVERLAY_BUILD
#include "forwarder_context.h"
#define PS1 (bb_forwarder_io->ps1)
#define ISOopen (PS1->open)
#define ISOclose (PS1->close)
#define ISOgetTN (PS1->tracks)
#define ISOgetTD (PS1->track_time)
#define ISOreadTrack (PS1->read_track)
#define cdrIsoMultidiskSelect (*PS1->disc_select)
#define cdrIsoMultidiskCount (*PS1->disc_count)
#define ps1_list_each (PS1->list_each)
#define disc_path (PS1->disc_path)
#else
#include "../../core/libpcsxcore/cdriso.h"
#include "library.h"

static const char *disc_path(int row, unsigned disc)
{
 const game_t *game = library_get(row);
 return game && game->ndiscs > 0 && game->ndiscs <= BB_FORWARDER_DISCS &&
        disc < (unsigned)game->ndiscs ? game->discs[disc] : NULL;
}
#endif

static uint32_t sectors(const uint8_t time[3])
{
	return ((uint32_t)time[0] * 60 + time[1]) * 75 + time[2];
}

// A shortcut start's poll draws its card and reads B about every 150 KB read.
static bool read_sector(void *ctx, uint32_t lba, uint8_t out[2048])
{
	static unsigned reads;
	if (!(++reads & 63) && BB_FORWARDER_POLLED((const bb_forwarder_poll *)ctx))
		return false;
	lba += 150;
	uint8_t time[3] = {(uint8_t)(lba / 4500), (uint8_t)(lba / 75 % 60), (uint8_t)(lba % 75)};
	uint8_t raw[2352];
	if (ISOreadTrack(time, raw))
		return false;
	const unsigned offset = raw[15] == 1 && raw[0] == 0 && raw[1] == 0xff ? 16 : 24;
	memcpy(out, raw + offset, 2048);
	return true;
}

static bool read_image(const char *path, uint8_t ids[][BB_FORWARDER_DISC_ID_SIZE], unsigned *count,
		       const bb_forwarder_poll *poll)
{
	unsigned more = 1;
	for (unsigned i = 0; i < more; ++i) {
		if (*count >= BB_FORWARDER_DISCS)
			return false;
		cdrIsoMultidiskSelect = i;
		int opened = ISOopen(path);
		bool ok = false;
		if (opened == 0) {
			more = cdrIsoMultidiskCount;
			uint8_t tracks[2], start[3], end[3];
			if (!ISOgetTN(tracks) && !ISOgetTD(1, start) &&
			    !ISOgetTD(tracks[1] > 1 ? 2 : 0, end) &&
			    sectors(start) == 150 && sectors(end) > 150) {
				ok = bb_forwarder_ps1_disc(read_sector, (void *)poll, sectors(end) - 150, ids[*count]);
			}
		}
		ISOclose();
		if (!ok)
			return false;
		++*count;
	}
	return true;
}

static bool playlist(const char *path)
{
	const char *dot = strrchr(path, '.');
	return dot && !strcasecmp(dot, ".m3u");
}

typedef struct {
	uint8_t (*ids)[BB_FORWARDER_DISC_ID_SIZE];
	unsigned count;
	const bb_forwarder_poll *poll;
} disc_list;

static bool stop_on_bad_disc(const char *path, void *ctx)
{
	disc_list *discs = ctx;
	return playlist(path) || !read_image(path, discs->ids, &discs->count, discs->poll);
}

static bool read_disc(const char *path, disc_list *discs)
{
	if (!playlist(path))
		return !stop_on_bad_disc(path, discs);
	unsigned before = discs->count;
	return !ps1_list_each(path, stop_on_bad_disc, discs) && discs->count > before;
}

bool bb_forwarder_identity_ps1(int row, const char *path, uint8_t out[32], const bb_forwarder_poll *poll)
{
	(void)path;
	if (!disc_path(row, 0))
		return false;
	unsigned previous = cdrIsoMultidiskSelect, previous_count = cdrIsoMultidiskCount;
	uint8_t ids[BB_FORWARDER_DISCS][BB_FORWARDER_DISC_ID_SIZE];
	disc_list discs = {.ids = ids, .poll = poll};
	bool ok = true;
	for (unsigned d = 0; d < BB_FORWARDER_DISCS && ok; ++d) {
		const char *disc = disc_path(row, d);
		if (!disc)
			break;
		ok = read_disc(disc, &discs);
	}
	cdrIsoMultidiskSelect = previous;
	cdrIsoMultidiskCount = previous_count;
	return ok && bb_forwarder_ps1_group(ids, discs.count, out);
}
