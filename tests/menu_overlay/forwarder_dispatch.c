#include <assert.h>

#include "bb_forwarder_overlay.h"
#include "bb_forwarder_platform.h"

static const bb_forwarder_platform platform;
static const bb_forwarder_launch shortcut;
static uint8_t arg[BB_FORWARDER_ARG_SIZE];
static bool valid_arg;
static const bb_forwarder_banner art = {.sound = BB_FW_SOUND_NONE};
static unsigned calls;
unsigned bb_forwarder_cover_edge;
unsigned bb_forwarder_failed_at;   /* the packer's (bb_forwarder.c): the check a failed add stopped at */

bb_forwarder_result bb_forwarder_add(const struct bb_system *system, int row,
 const char *short_title, const char *long_title, const char *publisher, const uint16_t pixels[BB_FORWARDER_ICON_PIXELS],
 const bb_forwarder_banner *banner)
{
 assert(!system && row == 12 && !short_title && !long_title && !publisher && !pixels && banner == &art);
 ++calls;
 bb_forwarder_cover_edge = 126;
 bb_forwarder_failed_at = BB_FW_AT_FULL;
 return BB_FW_FULL;
}

bb_forwarder_resolution bb_forwarder_resolve(const bb_forwarder_launch *launch, char *path, size_t cap)
{
 assert(launch == &shortcut && path && cap == 2);
 ++calls;
 return BB_FW_RESOLVE_CANCELED;
}

bool bb_forwarder_arg_valid(const uint8_t *input, size_t cap)
{
 return valid_arg && input == arg && cap == sizeof(arg);
}

bool bb_forwarder_installed_owner(uint64_t sender, const uint8_t digest[32])
{
 assert(sender == BB_FORWARDER_TITLE_FIRST && digest == arg + BB_FORWARDER_ID_OFFSET);
 ++calls;
 return true;
}

bb_forwarder_status bb_forwarder_status_query(const struct bb_system *system, int row, bool *cancel)
{
 assert(!system && row == 7 && cancel && !*cancel);
 ++calls;
 return BB_FW_STATUS_INSTALLED;
}

int main(void)
{
 bb_overlay_imports imports = {BB_FORWARDER_OVERLAY_ABI, sizeof(platform), &platform};
 bb_forwarder_overlay_request request = {.op = BB_FW_OVERLAY_ADD, .input.add = {.row = 12, .banner = &art}};
 assert(bb_forwarder_overlay_entry(NULL, &request) == UINT32_MAX);
 assert(bb_forwarder_overlay_entry(&imports, NULL) == UINT32_MAX);
 ++imports.abi;
 assert(bb_forwarder_overlay_entry(&imports, &request) == UINT32_MAX);
 --imports.abi;
 --imports.size;
 assert(bb_forwarder_overlay_entry(&imports, &request) == UINT32_MAX);
 ++imports.size;
 assert(calls == 0);
 assert(bb_forwarder_overlay_entry(&imports, &request) == (BB_FW_FULL | BB_FW_AT_FULL << 8 | 126u << 16));   /* the result, and the check it stopped at */

 char path[2];
 request = (bb_forwarder_overlay_request){
  .op = BB_FW_OVERLAY_RESOLVE,
  .input.resolve = {&shortcut, path, sizeof(path)},
 };
 assert(bb_forwarder_overlay_entry(&imports, &request) == BB_FW_RESOLVE_CANCELED);

 bool cancel = false;

 request = (bb_forwarder_overlay_request){
  .op = BB_FW_OVERLAY_OWNED,
  .input.owned = {BB_FORWARDER_TITLE_FIRST, arg},
 };
 assert(bb_forwarder_overlay_entry(&imports, &request) == 0);
 valid_arg = true;
 assert(bb_forwarder_overlay_entry(&imports, &request) == 1);
 request = (bb_forwarder_overlay_request){
  .op = BB_FW_OVERLAY_STATUS,
  .input.status = {NULL, 7, &cancel},
 };
 assert(bb_forwarder_overlay_entry(&imports, &request) == BB_FW_STATUS_INSTALLED);
 request.op = 99;
 assert(bb_forwarder_overlay_entry(&imports, &request) == UINT32_MAX);
 assert(calls == 4);
}
