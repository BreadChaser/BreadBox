/* A shortcut start's content check for NES: the cartridge read with the search's poll (every 4 KiB). */
#include "bb_forwarder_identity.h"
#include "cold_code.h"
#include "nes_cart.h"

BB_MENU_OBJECT_TEXT_CONST;

static bool polled(void *poll)
{
	return BB_FORWARDER_POLLED((const bb_forwarder_poll *)poll);
}

bool bb_forwarder_cart_nes(const char *path, bb_content_id *id, const bb_forwarder_poll *poll)
{
	return bb_nes_cart_read(path, id, NULL, NULL, NULL, NULL, poll ? polled : NULL, (void *)poll);
}
