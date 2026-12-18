#include <string.h>

#include "gba_cart.h"
#include "bb_forwarder_identity.h"
#include "cold_code.h"

BB_MENU_OBJECT_TEXT_CONST;

static bool polled(void *poll)
{
	return BB_FORWARDER_POLLED((const bb_forwarder_poll *)poll);
}

bool bb_forwarder_identity_gba(int row, const char *path, uint8_t out[32], const bb_forwarder_poll *poll)
{
	(void)row;
	gba_cart_id cart;
	if (!gba_cart_identify_peer_cancel(path, &cart, poll ? polled : NULL, (void *)poll))
		return false;
	memcpy(out, cart.digest, 32);
	return true;
}
