#include <string.h>
#include <strings.h>

#include "bb_forwarder_app.h"
#include "bb_forwarder_identity.h"
#include "bb_forwarder_search.h"
#include "bb_index.h"

#include "forwarder_context.h"

#define MENU (bb_forwarder_io->menu)

typedef struct {
	const bb_system_t *system;
	char verified[sizeof(((bb_catalog_item *)0)->path)]; // the path whose identity matched last
} search;

static const char *without_device(const char *path)
{
	return strncasecmp(path, "sdmc:/", 6) ? path : path + 5;
}

static bool hint_matches(void *arg, int row, const char *hint)
{
	const search *s = arg;
	bb_catalog_item item;
	return MENU->item(s->system, row, &item) &&
	       !strcasecmp(without_device(item.path), without_device(hint));
}

static bool poll_wait(void *unused)
{
	(void)unused;
	return MENU->cancel_search();
}

static bool catalog_identity(void *arg, int row, uint8_t digest[32])
{
	static const bb_forwarder_poll poll = {poll_wait, NULL};
	search *s = arg;
	bb_catalog_item item;
	struct stat st;
	if (!MENU->item(s->system, row, &item) || MENU->stat_path(item.path, &st) || !S_ISREG(st.st_mode) ||
	    !bb_forwarder_identity(s->system, row, &item, digest, bb_forwarder_identity_ps1, &poll))
		return false;
	memcpy(s->verified, item.path, sizeof(s->verified));
	return true;
}

static bool canceled(void *unused)
{
	(void)unused;
	return MENU->cancel_search();
}

// The hint is checked on every newly published snapshot while the index runs;
// once the index has ended (complete or with an error) every published row is
// searched. The first verified match starts, and only if its row still holds
// the verified path (a snapshot published in between is searched again).
// B and the wait card's Cancel are read throughout, also inside content checks.
bb_forwarder_resolution bb_forwarder_resolve(const bb_forwarder_launch *launch, char *path, size_t cap)
{
	const bb_system_t *system = launch->system;
	if (!system || !*MENU->index_root())
		return BB_FW_RESOLVE_MISSING;
	search s = {.system = system};
	bb_forwarder_catalog catalog = {
		.ctx = &s, .hint_matches = hint_matches, .identity = catalog_identity, .canceled = canceled,
	};
	unsigned seen = ~0u;
	int seen_count = -1;
	while (!canceled(NULL)) {
		MENU->index_service();
		MENU->index_poll(true);
		bb_index_status_t phase = MENU->index_status();
		// A finished index (complete, or ended by an error or its limit) waits up to
		// 30 s for the system's list to be published, then searches every row.
		bool done = phase == BB_INDEX_COMPLETE || phase == BB_INDEX_ERROR || phase == BB_INDEX_LIMITED;
		bool ended = (done && MENU->library_final(system)) || phase == BB_INDEX_IDLE;
		unsigned generation = MENU->generation(system);
		catalog.count = MENU->count(system);
		if (ended || generation != seen || catalog.count != seen_count) {
			seen = generation;
			seen_count = catalog.count;
			int row = bb_forwarder_find(&catalog, launch->arg, ended);
			bb_catalog_item item;
			if (row >= 0 && (!MENU->item(system, row, &item) || strcmp(item.path, s.verified))) {
				seen_count = -1; // republished while it was checked
				continue;
			}
			if (row >= 0) {
				if (canceled(NULL)) // the last look before a playlist is written or the game starts
					break;
				if (MENU->launch_row(system, row, &item, path, cap))
					return BB_FW_RESOLVE_OK;
				// The ordinary launch's one write: a multi-disc game's playlist.
				return item.discs > 1 ? BB_FW_RESOLVE_UNWRITTEN : BB_FW_RESOLVE_MISSING;
			}
			if (row == BB_FW_SEARCH_MISSING && ended) {
				if (canceled(NULL)) // Cancel inside the last candidate's check: no notice
					break;
				return phase == BB_INDEX_ERROR ? BB_FW_RESOLVE_UNLISTED : BB_FW_RESOLVE_MISSING;
			}
			if (row == BB_FW_SEARCH_CANCELED)
				continue;
		}
		if (!MENU->yield_search(done))
			return BB_FW_RESOLVE_UNLISTED;
	}
	return BB_FW_RESOLVE_CANCELED;
}
