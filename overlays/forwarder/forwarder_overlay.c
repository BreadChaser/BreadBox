#include "bb_forwarder_overlay.h"
#include "forwarder_context.h"

const bb_forwarder_platform *bb_forwarder_io;

unsigned bb_forwarder_overlay_entry(const bb_overlay_imports *imports, void *arg)
{
 if (!imports || imports->abi != BB_FORWARDER_OVERLAY_ABI ||
     imports->size != sizeof(bb_forwarder_platform) || !imports->table || !arg)
  return UINT32_MAX;

 const bb_forwarder_overlay_request *request = arg;
 bb_forwarder_io = imports->table;
 switch (request->op) {
 case BB_FW_OVERLAY_ADD: { // the result, and in bits 8-15 the check that failed (bb_forwarder_at)
  unsigned answer = bb_forwarder_add(request->input.add.system, request->input.add.row,
                                     request->input.add.short_title, request->input.add.long_title,
                                     request->input.add.publisher, request->input.add.fallback,
                                     request->input.add.banner);
  answer |= (bb_forwarder_failed_at & 0xffu) << 8;
  return answer | (bb_forwarder_cover_edge << 16);
 }
 case BB_FW_OVERLAY_RESOLVE:
  return bb_forwarder_resolve(request->input.resolve.launch, request->input.resolve.path,
                              request->input.resolve.cap);
 case BB_FW_OVERLAY_OWNED:
  return bb_forwarder_arg_valid(request->input.owned.arg, BB_FORWARDER_ARG_SIZE) &&
         bb_forwarder_installed_owner(request->input.owned.sender,
                                      request->input.owned.arg + BB_FORWARDER_ID_OFFSET);
 case BB_FW_OVERLAY_STATUS:
  return bb_forwarder_status_query(request->input.status.system, request->input.status.row,
                                   request->input.status.cancel);
 }
 return UINT32_MAX;
}
