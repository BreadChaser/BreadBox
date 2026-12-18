#include <assert.h>

#include "bb_forwarder_media_overlay.h"

_Static_assert(BB_FORWARDER_MEDIA_ABI == MEDIA_MANIFEST_ABI, "sealed media overlay ABI must match the app");
static const bb_forwarder_media_platform platform;
static bb_fw_ui_session session;
static unsigned calls;

bb_fw_step_action fw_ui_run_step(bb_fw_ui_session *s)
{
	assert(s == &session);
	++calls;
	return BB_FW_STEP_INSTALL;
}

void fw_ui_free_session(bb_fw_ui_session *s)
{
	assert(s == &session);
	++calls;
}

int main(void)
{
	bb_overlay_imports imports = { BB_FORWARDER_MEDIA_ABI, sizeof(platform), &platform };
	bb_fw_media_request req = { .op = BB_FW_MEDIA_OP_UI_STEP, .session = &session };
	assert(bb_forwarder_media_entry(NULL, &req) == UINT32_MAX);
	assert(bb_forwarder_media_entry(&imports, NULL) == UINT32_MAX);
	++imports.abi;
	assert(bb_forwarder_media_entry(&imports, &req) == UINT32_MAX);
	--imports.abi;
	--imports.size;
	assert(bb_forwarder_media_entry(&imports, &req) == UINT32_MAX);
	++imports.size;
	req.session = NULL;
	assert(bb_forwarder_media_entry(&imports, &req) == UINT32_MAX);
	req.session = &session;

	assert(bb_forwarder_media_entry(&imports, &req) == BB_FW_STEP_INSTALL);
	req.op = BB_FW_MEDIA_OP_FREE_SESSION;
	assert(bb_forwarder_media_entry(&imports, &req) == 0);
	req.op = 99;
	assert(bb_forwarder_media_entry(&imports, &req) == UINT32_MAX);
	assert(calls == 2);
	return 0;
}
