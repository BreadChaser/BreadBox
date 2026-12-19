#include "bb_forwarder_media_overlay.h"
#include "fw_media_context.h"

const bb_forwarder_media_platform *bb_fw_media_io;

bb_fw_step_action fw_ui_run_step(bb_fw_ui_session *s);
void fw_ui_free_session(bb_fw_ui_session *s);

unsigned bb_forwarder_media_entry(const bb_overlay_imports *imports, void *arg)
{
	if (!imports || imports->abi != BB_FORWARDER_MEDIA_ABI ||
	    imports->size != sizeof(bb_forwarder_media_platform) || !imports->table || !arg)
		return UINT32_MAX;

	const bb_fw_media_request *req = arg;
	if (!req->session)
		return UINT32_MAX;

	bb_fw_media_io = imports->table;
	switch (req->op) {
	case BB_FW_MEDIA_OP_UI_STEP:
		return (unsigned)fw_ui_run_step(req->session);
	case BB_FW_MEDIA_OP_FREE_SESSION:
		fw_ui_free_session(req->session);
		return 0;
	}
	return UINT32_MAX;
}
