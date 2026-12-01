/* Menu transitions only; no GPU work while servicing APT. */
#include <3ds.h>
#include <string.h>
#include "covers.h"
#include "app_log.h"
#include "cold_code.h"

unsigned covers_stop_ms, covers_max_stop_ms;
typedef enum { STOP_LAUNCH, STOP_SUSPEND, STOP_EXIT } stop_mode;
static unsigned lifecycle_change;
static bool launch_prepared;
void covers_launch_prepared(void) { launch_prepared=true; }
static PSX3D_COLD u64 wait_now(void) {return svcGetSystemTick() / (SYSCLOCK_ARM11 / 1000);}

static BB_MENU_CODE bool wait_for_stop(stop_mode mode)
{
 bool lifecycle = mode == STOP_LAUNCH;
 u64 start = wait_now();
 unsigned epoch = lifecycle_change;
 bool warned = false, ok = false;
 const char *pending = "background work";

 /* A forced APT hook must drain cover work before returning to the system. If a DNS
  * or SD call is wedged, waiting here can outlast the deadline. Process exit can
  * instead abandon cleanup, finish saves and terminate with those resources intact. */
 for (;;) {
  pending = covers_stop_pending();
  bool cover_pending = pending && !strncmp(pending, "cover", 5);
  if (wait_now() - start >= COVERS_STOP_DEADLINE_MS &&
      (mode != STOP_SUSPEND || (pending && !cover_pending))) break;
  /* Already drained: do not dispatch APT hooks that could resume work between
   * a successful launch preflight and the prepared core entry. */
  if (!pending && (!lifecycle || (epoch == lifecycle_change &&
      !aptShouldClose() && gspHasGpuRight() && !covers_wait_home()))) {ok = true; break;}
  if (lifecycle) {
   if (!aptMainLoop() || aptShouldClose() || !gspHasGpuRight() || epoch != lifecycle_change) {
    pending = covers_stop_pending(); break;
   }
   hidScanInput();
   if (hidKeysDown() & KEY_B) break;
   if (covers_wait_home()) {
    /* A live SOC consumer must not be carried into the HOME Menu. */
    if (!pending && covers_home_frame()) break;
   }
  }
  if (!warned && wait_now() - start >= 5000) {
   log_printf("covers: waiting over 5s for %s\n", pending ? pending : "lifecycle");
   warned = true;
  }
  svcSleepThread(10000000LL);
 }
 covers_stop_ms = wait_now() - start;
 if (covers_stop_ms > covers_max_stop_ms) covers_max_stop_ms = covers_stop_ms;
 if (!ok) {
  log_printf("covers: stopped waiting for %s after %u ms (deadline or cancellation)\n", pending ? pending : "lifecycle", covers_stop_ms);
 }
 return ok;
}

PSX3D_COLD bool covers_stop_wait(void)
{
 /* The pinned PlayStation entry calls this after the shared drain, without
  * starting a new wait or dispatching APT between the drain and core entry. */
 if(launch_prepared){launch_prepared=false;return true;}
 return wait_for_stop(STOP_LAUNCH);
}
PSX3D_COLD bool covers_stop_wait_apt(void)
{
 lifecycle_change++;
 return wait_for_stop(STOP_SUSPEND);
}

BB_MENU_CODE bool covers_stop_wait_exit(void) { return wait_for_stop(STOP_EXIT); }
