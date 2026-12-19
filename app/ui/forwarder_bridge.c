#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "app_log.h"
#include "app_input.h"
#include "app_main.h"
#include "bb_card_postcards.h"
#include "platform_video.h"
#include "uisound.h"
#include "bb_forwarder_media_overlay.h"
#include "bb_forwarder_overlay.h"
#include "bb_forwarder_ui.h"
#include "bb_forwarder_platform.h"
#include "bb_platform.h"
#include "bb_registry.h"
#include "cold_code.h"
#include "covers.h"
#include "library_model.h"
#include "ui.h"
#include "ui_format.h"

BB_MENU_OBJECT_TEXT_CONST;

const char bb_forwarder_shortcut_label[] = "Home Menu shortcut";

extern bool bb_forwarder_media_3ds_begin(void (*top_bg)(void *), void *top_ud);
extern void bb_forwarder_media_3ds_release_gpu(void);
extern void bb_forwarder_media_3ds_end(void);
extern void bb_forwarder_media_progress(const char *title, const char *message, bool can_cancel);
extern bool bb_forwarder_find_snapshot(const bb_system_t *, const char *, const char *, char *, size_t);
extern bool bb_forwarder_turbo_adapter(const bb_system_t *, const char *, const bb_fw_turbo_sink *);
extern bool bb_forwarder_has_disc_audio(const bb_system_t *);

// The shortcut screen failed to open: the plain failure dialog with the reason that is true for the case.
static BB_MENU_TEXT_CONST const char fw_fail_title[] = "Couldn't add to Home Menu";
static BB_MENU_TEXT_CONST const char fw_fail_memory[] = "Not enough memory";
static BB_MENU_TEXT_CONST const char fw_fail_game[] = "Game not found";
static BB_MENU_TEXT_CONST const char fw_fail_screen[] = "Not available right now";
static BB_MENU_TEXT_CONST const char fw_fail_back[] = "A  Back";
static void fw_tell(const char *why)
{
 ui_confirm_action(fw_fail_title, why, fw_fail_back, false);
}

// One overlay call; a refused or failed load is logged (it otherwise looks like nothing happened).
static bb_overlay_status overlay_status BB_MENU_BSS;   // the last call's, for the install's kept reason line
static unsigned call_overlay(const char *name, uint32_t tag, const bb_overlay_imports *imports, void *request,
 unsigned fallback)
{
 unsigned result = 0;
 bb_overlay_status status = bb_menu_overlay_call(name, tag, imports, request, &result);
 overlay_status = status;
 if (status != BB_OVERLAY_OK || result == UINT32_MAX) {
  log_printf("forwarder: %s overlay status %d result %u\n", name, (int)status, result);
  return fallback;
 }
 return result;
}

static unsigned call_forwarder(bb_forwarder_overlay_request *request, unsigned fallback)
{
 const bb_overlay_imports imports = {
  .abi = BB_FORWARDER_OVERLAY_ABI, .size = sizeof(bb_forwarder_platform_3ds), .table = &bb_forwarder_platform_3ds,
 };
 return call_overlay("forwarder", BB_OVERLAY_TAG_FORWARDER, &imports, request, fallback);
}

static unsigned call_media(bb_fw_media_request *request, unsigned fallback)
{
 const bb_overlay_imports imports = {
  .abi = BB_FORWARDER_MEDIA_ABI, .size = sizeof(bb_forwarder_media_platform_3ds), .table = &bb_forwarder_media_platform_3ds,
 };
 return call_overlay("forwarder_media", BB_OVERLAY_TAG_FORWARDER_MEDIA, &imports, request, fallback);
}

bb_forwarder_result bb_forwarder_add(const bb_system_t *system, int row, const char *short_title,
 const char *long_title, const char *publisher, const uint16_t fallback[BB_FORWARDER_ICON_PIXELS],
 const bb_forwarder_banner *banner)
{
 unsigned answer = BB_FW_UNAVAILABLE | BB_FW_AT_APP << 8;
 overlay_status = BB_OVERLAY_OK;
 if (!envIsHomebrew() && !bb_session_active() && !aptShouldClose() && system) {
  bb_forwarder_overlay_request request = {
   .op = BB_FW_OVERLAY_ADD,
   .input.add = {system, row, short_title, long_title, publisher, fallback, banner},
  };
  answer = call_forwarder(&request, BB_FW_UNAVAILABLE | BB_FW_AT_OVERLAY << 8);
 }
 log_kept("forwarder: add %s cover=%u rc=%u step=%u ov=%d\n", system ? system->id : "-",
  answer >> 16, answer & 0xff, answer >> 8 & 0xff, (int)overlay_status);
 return (bb_forwarder_result)(answer & 0xff);
}

void ui_begin_text(void);

typedef struct {
 void (*top)(void *);
 void *ud;
 bool canceled;
} check_view;

static void check_top(void *arg)
{
 check_view *v = arg;
 v->top(v->ud);
}

static void check_bottom(void *arg)
{
 bool canceled = ((check_view *)arg)->canceled;
 unsigned phase = (osGetTime() / 10) % 200;
 int position = phase > 100 ? 200 - phase : phase;
 r15_draw_progress_screen(bb_forwarder_shortcut_label, NULL, R15_SCR_PROG_MOVING_START - position, !canceled);
}

static bool fw_check_frame(bool canceled, void (*top)(void *), void *ud)
{
 if (!aptMainLoop() || !gspHasGpuRight()) {
  svcSleepThread(10000000);
  return false;
 }
 music_update();
 ui_begin_text();
 check_view view = {top, ud, canceled};
 video_present_vsync(false, top ? check_top : NULL, check_bottom, &view);
 input_poll();
 return !(r15_progress_touch(input_keys_down()) & KEY_B);
}

#include "forwarder_check.inc"

bb_forwarder_resolution bb_forwarder_resolve(const bb_forwarder_launch *launch, char *path, size_t cap)
{
 bb_forwarder_overlay_request request = {
  .op = BB_FW_OVERLAY_RESOLVE,
  .input.resolve = {launch, path, cap},
 };
 return call_forwarder(&request, BB_FW_RESOLVE_MISSING);
}

#ifdef BB_UI_FIXTURES
/* Test hook (fixture builds only): the emulator cannot install a shortcut, so a
 * one-shot file stands in for its delivered argument. Its ownership is taken
 * from the canonical argument check alone; everything after runs as shipped. */
#include "../services/bb_forwarder_arg.c"   /* the canonical wire check: fixture builds link it here */
#define FORWARDER_FIXTURE "sdmc:/3ds/BreadBox/forwarder-fixture.arg"
static bb_forwarder_boot fixture_receive(bb_forwarder_launch *launch)
{
 FILE *f = fopen(FORWARDER_FIXTURE, "rb");
 if (!f)
  return BB_FW_BOOT_NORMAL;
 size_t n = fread(launch->arg, 1, sizeof(launch->arg), f);
 fclose(f);
 remove(FORWARDER_FIXTURE);
 if (n != sizeof(launch->arg) || !bb_forwarder_arg_valid(launch->arg, sizeof(launch->arg)))
  return BB_FW_BOOT_BAD;
 launch->system = bb_system_by_id((const char *)launch->arg + BB_FORWARDER_SYSTEM_OFFSET);
 return launch->system ? BB_FW_BOOT_READY : BB_FW_BOOT_BAD;
}
#endif

unsigned bb_forwarder_package_old_mib(void)
{
 return bb_forwarder_old_mib(bb_forwarder_platform_3ds.menu);
}

bb_forwarder_boot bb_forwarder_receive(bb_forwarder_launch *launch)
{
 if (envIsHomebrew())
  return BB_FW_BOOT_NORMAL;
 memset(launch, 0, sizeof(*launch));
#ifdef BB_UI_FIXTURES
 bb_forwarder_boot fixture = fixture_receive(launch);   /* the emulator also delivers an argument of its own */
 if (fixture != BB_FW_BOOT_NORMAL)
  return fixture;
#endif
 bool received = false;
 u64 sender = 0;
 if (R_FAILED(APT_ReceiveDeliverArg(launch->arg, sizeof(launch->arg), NULL, &sender, &received)) ||
     !received)
  return BB_FW_BOOT_NORMAL;
 const uint64_t offset = sender - BB_FORWARDER_TITLE_FIRST;
 if (memcmp(launch->arg, "BBFW", 4) && ((offset & 0xff) || (offset >> 8) >= BB_FORWARDER_TITLE_SLOTS))
  return BB_FW_BOOT_NORMAL;
 bb_forwarder_overlay_request request = {
  .op = BB_FW_OVERLAY_OWNED,
  .input.owned = {sender, launch->arg},
 };
 if (call_forwarder(&request, 0) != 1)
  return BB_FW_BOOT_BAD;
 launch->system = bb_system_by_id((const char *)launch->arg + BB_FORWARDER_SYSTEM_OFFSET);
 return launch->system ? BB_FW_BOOT_READY : BB_FW_BOOT_BAD;
}

// --- Library row lookup ---
static int find_library_row(const bb_system_t *sys, const char *path)
{
 if (!sys || !path || !path[0])
  return -1;
 int n = bb_system_library_count(sys);
 for (int i = 0; i < n; ++i) {
  bb_catalog_item item;
  if (bb_library_item(sys, i, &item) && !strcmp(item.path, path))
   return i;
 }
 return -1;
}

// --- Universal silent turbo-boot audio capture (releases menu GPU/RAM safely for Old 3DS) ---
typedef struct {
 int16_t *buf;
 unsigned len, cap, target_rate;
 uint64_t frac_pos;
 unsigned src_rate;
 bool sound_started;
 bool canceled;
} turbo_capture;

static bool turbo_push(void *ctx, const int16_t *pcm, size_t frames, unsigned rate)
{
 turbo_capture *c = ctx;
 if (!c->buf || c->len >= c->cap || !pcm || !frames || rate < 8000u || rate > 96000u)
  return false;
 if (c->src_rate != rate) {
  c->src_rate = rate;
  c->frac_pos = 0;
 }
 uint64_t step = ((uint64_t)rate << 16) / c->target_rate;
 for (size_t i = 0; i < frames && c->len < c->cap; ++i) {
  int16_t m = (int16_t)(((int32_t)pcm[2u * i] + (int32_t)pcm[2u * i + 1u]) >> 1);
  if (!c->sound_started) {
   int32_t a = m < 0 ? -m : m;
   if (a < 320) continue; // Skip leading boot silence so buffer captures real audio
   c->sound_started = true;
  }
  while (c->frac_pos < UINT64_C(0x10000) && c->len < c->cap) {
   c->buf[c->len++] = m;
   c->frac_pos += step;
  }
  if (c->frac_pos >= UINT64_C(0x10000))
   c->frac_pos -= UINT64_C(0x10000);
 }
 return c->len < c->cap;
}

static bool turbo_enough(void *ctx)
{
 const turbo_capture *c = ctx;
 return c->len >= c->cap;
}

static bool turbo_canceled(void *ctx)
{
 turbo_capture *c = ctx;
 if (!aptMainLoop() || aptShouldClose()) {
  c->canceled = true;
  return true;
 }
 hidScanInput();
 if (hidKeysDown() & KEY_B) {
  c->canceled = true;
  return true;
 }
 return false;
}

static void run_turbo_audio(bb_fw_ui_session *s)
{
 s->turbo_attempted = true;
 s->turbo_canceled = false;
 free(s->turbo_pcm);
 s->turbo_pcm = NULL;
 s->turbo_frames = 0;
 s->turbo_rate = 0;

 bb_forwarder_media_progress("Pulling sound from game", s->title, false);   // the card goes with the GPU, so it offers no button; B still stops the capture
 bb_forwarder_media_3ds_release_gpu();
 // Cleanly release menu GPU/memory via bb_launch_drain + bb_session_begin so Old 3DS never OOMs.
 if (!bb_launch_drain(s->game_path))
  return;
 bb_launch launch = { .path = s->game_path, .title = s->title, .slot = BB_SLOT_NONE, .stereo = -1 };
 if (!bb_session_begin(s->system, &launch)) {
  bb_launch_cancel_prepared();
  covers_resume();
  return;
 }

 // Capture up to 12 s of non-silent mono audio at 16 kHz (384 KiB) to stay safe on Old 3DS.
 unsigned rate = BB_FW_CLIP_RATE_LOW;
 unsigned cap = rate * 12u;
 int16_t *buf = malloc((size_t)cap * sizeof(int16_t));
 turbo_capture cap_ctx = { .buf = buf, .cap = cap, .target_rate = rate };
 if (buf) {
  bb_fw_turbo_sink sink = { &cap_ctx, turbo_push, turbo_enough, turbo_canceled };
  bb_forwarder_turbo_adapter(s->system, s->game_path, &sink);
 }
 bb_session_end();
 bb_launch_cancel_prepared();
 covers_resume();

 s->turbo_canceled = cap_ctx.canceled;
 if (!cap_ctx.canceled && buf && cap_ctx.len >= rate / 2u) {
  s->turbo_pcm = buf;
  s->turbo_frames = cap_ctx.len;
  s->turbo_rate = rate;
 } else {
  free(buf);
 }
}

void bb_forwarder_ui_open(const bb_system_t *sys, const char *path, const char *key,
 const char *title, void (*top)(void *), void *ud)
{
 if (!sys || !path || bb_session_active() || aptShouldClose())
  return;
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 ui_menu_read_frame(bb_forwarder_shortcut_label, top, ud);
#endif
 int row = find_library_row(sys, path);
 bb_catalog_item item;
 if (row < 0 || !bb_library_item(sys, row, &item)) {
  log_printf("forwarder: %s is not a library row\n", path);
  fw_tell(fw_fail_game);
  return;
 }

 bb_fw_ui_session *s = calloc(1, sizeof(*s));
 if (!s) {
  fw_tell(fw_fail_memory);
  return;
 }
 s->system = sys;
 s->row = row;
 snprintf(s->system_id, sizeof(s->system_id), "%s", sys->id);
 ui_shortcut_title(title && title[0] ? title : item.title, item.title, item.path, s->title, sizeof(s->title));
 snprintf(s->game_path, sizeof(s->game_path), "%s", item.path);
 snprintf(s->game_key, sizeof(s->game_key), "%s", key ? key : item.key);
 s->cover_id = item.cover_id;
 s->has_disc_audio = bb_forwarder_has_disc_audio(sys);
 s->homebrew = envIsHomebrew();
 if (!fw_check_run(s, top, ud)) {
  free(s);
  return;
 }
 s->sound_mode = BB_FW_SOUND_DEFAULT;
 s->selected_clip = -1;

 if (!bb_forwarder_media_3ds_begin(top, ud)) {   // the low-memory Old 3DS case: say so, stay where it was opened
  fw_tell(fw_fail_memory);
  free(s);
  return;
 }

 bool failed = false;
 for (;;) {
  bb_fw_media_request req = { .op = BB_FW_MEDIA_OP_UI_STEP, .session = s };
  bb_fw_step_action act = (bb_fw_step_action)call_media(&req, BB_FW_STEP_EXIT);
  const bool refused = overlay_status != BB_OVERLAY_OK;   // read before the cleanup call below overwrites it
  if (act == BB_FW_STEP_EXIT || !aptMainLoop()) {
   if (refused)
    failed = true;
   break;
  }

  if (act == BB_FW_STEP_TURBO_AUDIO) {
   run_turbo_audio(s);
   continue;
  }

  if (act == BB_FW_STEP_INSTALL) {
   bb_forwarder_media_progress(
    s->already_installed ? "Updating Home Menu shortcut" : "Adding to Home Menu",
    s->title, false);   // Cancel appears when the package starts writing and goes before it is finished
   bb_forwarder_banner art = { .system = s->system_id, .sound = s->sound_mode };
   if (s->top_custom && s->top_pixels && s->top_w && s->top_h) {
    const bb_package *pk = s->system->package;
    art.front = (bb_forwarder_picture){
     .pixels = s->top_pixels, .width = s->top_w, .height = s->top_h,
     .format = BB_FW_RGB565, .crop = !(pk && pk->style == BB_PACKAGE_CASE),
    };
   }
   if (s->icon_custom && s->icon_pixels)
    art.icon = s->icon_pixels;
   if (s->sound_mode == BB_FW_SOUND_PCM16) {
    const bb_fw_clip *clip = s->selected_clip >= 0 && (unsigned)s->selected_clip < s->pulled_clips.count
     ? &s->pulled_clips.clips[s->selected_clip]
     : &s->wav_clip;
    if (clip->samples && clip->frames && clip->rate) {
     art.samples = clip->samples;
     art.frames = clip->frames;
     art.rate = clip->rate;
    } else {
     art.sound = BB_FW_SOUND_DEFAULT;
    }
   }
   s->install_result = bb_forwarder_add(s->system, s->row, s->title, s->title, "BreadBox", NULL, &art);
   s->have_install_result = true;
  }
 }

 bb_fw_media_request clean = { .op = BB_FW_MEDIA_OP_FREE_SESSION, .session = s };
 call_media(&clean, 0);
 bb_forwarder_media_3ds_end();
 free(s);
 if (failed)
  fw_tell(fw_fail_screen);
}
