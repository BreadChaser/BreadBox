/* Host regression test for app/settings/settings_home_stub.c post-close state:
 * verifies settings_ui_take_folders() and settings_ui_hands_row() survive
 * on-demand/poison=1 transient ingame.bbp release and forced reload failures.
 * GPL-2.0-or-later. */
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "bb_feature_ui.h"
#include "bb_registry.h"
#include "bb_settings.h"
#include "ingame_image.h"
#include "settings_turn.h"
#include "settings_ui.h"
#include "ui.h"

/* Fake image-side BSS wiped on every bb_ingame_image_release() (models poison=1 unmap). */
static bool img_loaded;
static unsigned img_depth;
static bool img_force_load_fail;
static bool img_folders_requested;
static bool img_hands_preview;
static bool img_set_folders_on_run;
static bool img_set_hands_during_run;
static bool img_hands_seen_while_open;
static int img_load_count;
static int img_release_count;
static int unavailable_notices;

static bool fake_img_take_folders(void)
{
 bool r = img_folders_requested;
 img_folders_requested = false;
 return r;
}

static bool fake_img_hands_row(void)
{
 return img_hands_preview;
}

static void fake_img_run_common(void)
{
 if(img_set_hands_during_run) {
  img_hands_preview = true;
  img_hands_seen_while_open = settings_ui_hands_row();
 }
 if(img_set_folders_on_run)
  img_folders_requested = true;
 /* Matches settings_ui.c: hands_preview resets on exit unless test wants it kept. */
 img_hands_preview = false;
}

static void fake_img_settings_run(const struct bb_system *s, const bb_settings_context *c,
                                  void (*top)(void *), void *ud)
{
 (void)s; (void)c; (void)top; (void)ud;
 fake_img_run_common();
}

static void fake_img_settings_room_run(const ui_destination *scene, void (*look_changed)(void))
{
 (void)scene; (void)look_changed;
 fake_img_run_common();
}

static void fake_img_settings_game(const struct bb_system *s, const char *p, const char *k,
                                   const char *t, void (*top)(void *), void *ud)
{
 (void)s; (void)p; (void)k; (void)t; (void)top; (void)ud;
 fake_img_run_common();
}

static bool fake_img_settings_ui_run(bool game, void (*top)(void *))
{
 (void)game; (void)top;
 fake_img_run_common();
 return true;
}

static bb_ingame_exports fake_exports = {
 .size = sizeof(bb_ingame_exports),
 .settings_run = fake_img_settings_run,
 .settings_room_run = fake_img_settings_room_run,
 .settings_game = fake_img_settings_game,
 .settings_ui_run = fake_img_settings_ui_run,
 .settings_ui_take_folders = fake_img_take_folders,
 .settings_ui_hands_row = fake_img_hands_row,
};

/* Stubs required by settings_home_stub.c */
bool bb_ingame_image_loaded(void) { return img_loaded; }

bool bb_ingame_image_load(void)
{
 if(img_loaded)
  return true;
 if(img_force_load_fail)
  return false;
 img_loaded = true;
 img_load_count++;
 return true;
}

bool bb_ingame_image_acquire(void)
{
 if(!img_loaded && !bb_ingame_image_load())
  return false;
 img_depth++;
 return true;
}

void bb_ingame_image_release_ref(void)
{
 if(bb_ingame_ref_should_release(&img_depth, false))
  bb_ingame_image_release();
}

void bb_ingame_image_release(void)
{
 img_depth = 0u;
 if(!img_loaded)
  return;
 img_loaded = false;
 img_release_count++;
 /* Poison/wipe all image BSS state just like MEMOP_FREE + udf #0. */
 img_folders_requested = false;
 img_hands_preview = false;
}

const bb_ingame_exports *bb_ingame_image_exports(void)
{
 return img_loaded ? &fake_exports : NULL;
}

bool aptMainLoop(void) { return true; }
bool aptShouldClose(void) { return false; }
bool gspHasGpuRight(void) { return true; }

bool ui_confirm_action(const char *title, const char *body, const char *button, bool running)
{
 (void)title; (void)body; (void)button; (void)running;
 unavailable_notices++;
 return true;
}

const bb_system_t *bb_session_system(void) { return NULL; }
bool bb_cheats_ui(const bb_cheat_ops *ops, bool in_game) { (void)ops; (void)in_game; return false; }

static void reset_fakes(void)
{
 img_loaded = false;
 img_depth = 0u;
 img_force_load_fail = false;
 img_folders_requested = false;
 img_hands_preview = false;
 img_set_folders_on_run = false;
 img_set_hands_during_run = false;
 img_hands_seen_while_open = false;
 img_load_count = 0;
 img_release_count = 0;
 unavailable_notices = 0;
}

int main(void)
{
 /* 1. On-demand / poison=1 transient cycle (Home Settings and Pause -> Settings share one path):
  *    Settings > Games folder MUST survive bb_ingame_image_release(), and hands_row MUST reflect
  *    true while open and false after close even with the image unmapped. */
 reset_fakes();
 img_set_folders_on_run = true;
 img_set_hands_during_run = true;
 bb_settings_room_run(NULL, NULL);
 assert(!img_loaded);
 assert(img_load_count == 1 && img_release_count == 1);
 assert(img_hands_seen_while_open);
 assert(!settings_ui_hands_row());
 assert(settings_ui_take_folders());
 assert(!settings_ui_take_folders());

 /* 2. Same under bb_settings_run() and settings_ui_run() transient cycles. */
 reset_fakes();
 img_set_folders_on_run = true;
 bb_settings_run(NULL, NULL, NULL, NULL);
 assert(!img_loaded);
 assert(settings_ui_take_folders());
 assert(!settings_ui_take_folders());

 reset_fakes();
 img_set_folders_on_run = true;
 assert(settings_ui_run(false, NULL));
 assert(!img_loaded);
 assert(settings_ui_take_folders());
 assert(!settings_ui_take_folders());

 /* 3. Forced reload failure after release (outer ref / BB_INGAME_KEEP_AT_HOME=1 case). */
 reset_fakes();
 img_loaded = true;
 img_depth = 1u;
 img_set_folders_on_run = true;
 bb_settings_room_run(NULL, NULL);
 assert(img_loaded && img_depth == 1u);
 bb_ingame_image_release();
 img_force_load_fail = true;
 assert(!bb_ingame_image_load());
 assert(!bb_ingame_image_loaded());
 assert(settings_ui_take_folders());
 assert(!settings_ui_take_folders());

 /* 4. Unconsumed folders flag does not leak into a subsequent Settings visit. */
 reset_fakes();
 img_set_folders_on_run = true;
 bb_settings_run(NULL, NULL, NULL, NULL);
 img_set_folders_on_run = false;
 bb_settings_run(NULL, NULL, NULL, NULL);
 assert(!settings_ui_take_folders());

 /* 5. Unavailable notice fires cleanly if load fails at entry. */
 reset_fakes();
 img_force_load_fail = true;
 bb_settings_room_run(NULL, NULL);
 assert(unavailable_notices == 1);
 assert(!settings_ui_take_folders());

 puts("settings_home_stub post-close state host tests PASS");
 return 0;
}
