// The editor and the checker use the same overlay slot. Keep the menu
// modal and the session alive until the worker has left that slot.
typedef struct {
 bb_fw_ui_session *session;
 bool cancel;
 bool ready;
} fw_check;

static void fw_check_worker(void *arg)
{
 fw_check *check = arg;
 bb_fw_ui_session *s = check->session;
 if (!s->homebrew) {
  bb_forwarder_overlay_request request = {
   .op = BB_FW_OVERLAY_STATUS, .input.status = {s->system, s->row, &check->cancel},
  };
  unsigned result = call_forwarder(&request, BB_FW_STATUS_UNAVAILABLE);
  if (result != BB_FW_STATUS_NONE && result != BB_FW_STATUS_INSTALLED)
   return;
  s->already_installed = result == BB_FW_STATUS_INSTALLED;
 }
 if (__atomic_load_n(&check->cancel, __ATOMIC_ACQUIRE))
  return;
 s->has_snapshot = bb_forwarder_find_snapshot(s->system, s->game_path, s->game_key,
                                             s->snapshot_path, sizeof(s->snapshot_path));
 check->ready = true;
}

static bool fw_check_run(bb_fw_ui_session *s, void (*top)(void *), void *ud)
{
 static bool busy BB_MENU_BSS;
 if (busy) return false;
 busy = true;
 fw_check check = {.session = s};
 Thread worker = NULL;
 bool canceled = false;
 // No page transitions or catalog publications while the worker uses the row.
 // Never detach or kill a thread inside AM or an atomic ledger replacement.
 do {
  if (!fw_check_frame(canceled, top, ud)) {
   canceled = true;
   __atomic_store_n(&check.cancel, true, __ATOMIC_RELEASE);
  }
  if (!worker) {
   if (canceled) break;
   if (!bb_card_postcards_ready()) continue;
   worker = threadCreate(fw_check_worker, &check, 96 * 1024, 0x31, g_new3ds ? 2 : 0, false);
   if (!worker) break;
  }
 } while (!worker || threadJoin(worker, 0) != 0);
 if (worker) threadFree(worker);
 busy = false;
 if (canceled) return false;
 if (!check.ready && !aptShouldClose() && gspHasGpuRight()) fw_tell(fw_fail_screen);
 return check.ready;
}
