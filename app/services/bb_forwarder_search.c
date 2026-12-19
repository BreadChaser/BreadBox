#include <string.h>

#include "bb_forwarder_search.h"

int bb_forwarder_find(const bb_forwarder_catalog *catalog, const uint8_t arg[BB_FORWARDER_ARG_SIZE], bool all)
{
	if (!bb_forwarder_arg_valid(arg, BB_FORWARDER_ARG_SIZE))
		return BB_FW_SEARCH_MISSING;
	const char *hint = (const char *)arg + BB_FORWARDER_PATH_OFFSET;
	const uint8_t *expected = arg + BB_FORWARDER_ID_OFFSET;
	// Pass 0 checks the rows the hint names, pass 1 every other row.
	for (int pass = 0; pass < (all ? 2 : 1); ++pass) {
		for (int row = 0; row < catalog->count; ++row) {
			if (catalog->canceled && catalog->canceled(catalog->ctx))
				return BB_FW_SEARCH_CANCELED;
			bool named = *hint && catalog->hint_matches(catalog->ctx, row, hint);
			uint8_t digest[32];
			if (named == (pass == 0) && catalog->identity(catalog->ctx, row, digest) &&
			    !memcmp(digest, expected, 32))
				return row;
		}
	}
	return BB_FW_SEARCH_MISSING;
}
