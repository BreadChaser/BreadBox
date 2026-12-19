/* Exercise the modal controller with a worker that completes on a chosen frame. */
#include <assert.h>
#include <string.h>
#include "bb_forwarder_overlay.h"
#include "bb_forwarder_media_overlay.h"

#define BB_MENU_BSS
typedef void *Thread;
static unsigned answer, frames, checks, snapshots, creates, joins, frees, cancel_at;
static bool g_new3ds, refuse, nested;
static void (*run)(void *);
static void *job;
static bool fw_check_run(bb_fw_ui_session *, void (*)(void *), void *);
static unsigned dialogs;
static const char fw_fail_screen[] = "failed";
static bool aptShouldClose(void) { return false; }
static bool gspHasGpuRight(void) { return true; }
static void fw_tell(const char *msg) { assert(msg == fw_fail_screen); ++dialogs; }
static void draw(void *arg) { assert(arg == &frames); }

static bool fw_check_frame(bool canceled, void (*top)(void *), void *ud)
{
 assert(top == draw && ud == &frames);
 // The worker has published ready just before input is sampled on the last frame.
 if (frames == 4 && cancel_at == 5) run(job);
 assert(canceled == (cancel_at && frames >= cancel_at));
 if (++frames == 3 && nested) {
  bb_fw_ui_session other = {0};
  assert(!fw_check_run(&other, draw, &frames));
 }
 return frames != cancel_at;
}
static bool bb_card_postcards_ready(void) { return frames >= 2; }
static Thread threadCreate(void (*fn)(void *), void *arg, unsigned stack, int prio, int core, bool detach)
{
 assert(stack && prio == 0x31 && core == (g_new3ds ? 2 : 0) && !detach);
 assert(++creates == 1);
 run = fn;
 return refuse ? NULL : (job = arg);
}
static int threadJoin(Thread t, int timeout)
{
 assert(t == job && !timeout);
 if (++joins < 4) return 1;
 if (cancel_at != 5) run(job);
 return 0;
}
static void threadFree(Thread t) { assert(t == job && joins == 4); ++frees; }
static unsigned call_forwarder(bb_forwarder_overlay_request *r, unsigned fallback)
{
 assert(r->op == BB_FW_OVERLAY_STATUS && fallback == BB_FW_STATUS_UNAVAILABLE);
 assert(r->input.status.row == 7 && *r->input.status.cancel == (cancel_at == 3));
 assert(++checks == 1);
 return answer; /* Even a success racing cancellation must never enter the editor. */
}
static bool bb_forwarder_find_snapshot(const struct bb_system *sys, const char *path, const char *key,
                                       char *out, size_t cap)
{
 (void)sys; (void)path; (void)key; (void)out; (void)cap;
 ++snapshots;
 return true;
}
#include "forwarder_check.inc"

static void check(unsigned status, unsigned stop, bool fail, bool expect)
{
 dialogs = frames = checks = snapshots = creates = joins = frees = 0;
 answer = status;
 cancel_at = stop;
 refuse = fail;
 bb_fw_ui_session s = {.row = 7};
 assert(fw_check_run(&s, draw, &frames) == expect);
 unsigned launched = !fail && stop != 1;
 assert(checks == launched && frees == launched && snapshots == (expect || stop == 5));
 assert(frames == (launched ? 5u : stop ? 1u : 2u));
 assert(dialogs == (!expect && !stop));
 if (expect) assert(s.has_snapshot && s.already_installed == (status == BB_FW_STATUS_INSTALLED));
}
int main(void)
{
 check(BB_FW_STATUS_NONE, 0, false, true);
 g_new3ds = nested = true;
 check(BB_FW_STATUS_INSTALLED, 0, false, true);
 check(BB_FW_STATUS_UNAVAILABLE, 0, false, false);
 check(BB_FW_STATUS_INSTALLED, 3, false, false);
 check(BB_FW_STATUS_NONE, 5, false, false);
 check(BB_FW_STATUS_NONE, 1, false, false);
 check(BB_FW_STATUS_NONE, 0, true, false);
 check(BB_FW_STATUS_NONE, 0, false, true);
 return 0;
}
