#include <string.h>

#include "bb_forwarder_identity.h"
#include "bb_forwarder_tx.h"
#include "forwarder_context.h"

bool bb_forwarder_identity(const bb_system_t *system, int row, const bb_catalog_item *item,
			   uint8_t out[32], bb_forwarder_system_identity ps1, const bb_forwarder_poll *poll)
{
	if (!system || !item || !item->path[0])
		return false;

	uint8_t key[20 + 32 + BB_KEY_LEN] = "BBFW";
	size_t len = strlen(bb_forwarder_io->menu->system_id(system));
	if (!len || len >= BB_FORWARDER_SYSTEM_SIZE)
		return false;
	memcpy(key + 4, bb_forwarder_io->menu->system_id(system), len);
	bool handled;
	bool verified = bb_forwarder_io->menu->identity_adapter(system, row, item->path, key + 20, &handled, ps1, poll);
	if (handled && !verified)
		return false;
	if (!handled) {
		bb_content_id id = {0};
		if (!bb_forwarder_io->menu->cart_identity(system, item->path, &id, poll) || !id.key[0])
			return false;
		for (unsigned i = 0; i < 4; ++i)
			key[20 + i] = (uint8_t)(id.crc >> (8 * i));
		memcpy(key + 52, id.key, sizeof(id.key));
	}
	return bb_forwarder_digest(key, sizeof(key), out);
}
