/* 4-face-button shared controls (SNES / NDS) and 2-face backward compatibility (GB, NES, GBA)
 * with BB_RETRO_SPEED enabled: declarative bb_system_t capabilities, non-conflicting Pause,
 * X/Y + Turbo X/Y mapping and persistence, Old/New 3DS Rewind rules, and Controls diagram view. */
#define _GNU_SOURCE
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <libretro.h>
#include "app_input.h"
#include "bb_settings.h"
#include "bb_system.h"
#include "control_runtime.h"
#include "cd_backends.h"

uint32_t bb_button_time;
static const uint32_t keys[BB_CONTROL_BUTTONS] = {
 1u << 0, 1u << 1, 1u << 2, 1u << 3, 1u << 4, 1u << 5, 1u << 6,
 1u << 7, 1u << 8, 1u << 9, 1u << 10, 1u << 11, 1u << 12, 1u << 13,
};

static const bb_system_t sys_gb = {
 .id = "gb", .controls = true, .fast_forward = true, .rewind = true,
};
static const bb_system_t sys_nes = {
 .id = "nes", .controls = true,
};
static const bb_system_t sys_gba = {
 .id = "gba", .controls = true, .control_shoulders = true,
 .fast_forward = true, .rewind = true, .rewind_old_off = true,
};
static const bb_system_t sys_snes = {
 .id = "snes", .controls = true, .control_shoulders = true, .control_four_face = true,
 .fast_forward = true, .rewind = true,
};
static const bb_system_t sys_four_plain = {
 .id = "four", .controls = true, .control_four_face = true,
};

const bb_system_t *bb_system_by_id(const char *id)
{
 if (!id) return NULL;
 if (!strcmp(id, "gb")) return &sys_gb;
 if (!strcmp(id, "nes")) return &sys_nes;
 if (!strcmp(id, "gba")) return &sys_gba;
 if (!strcmp(id, "snes")) return &sys_snes;
 if (!strcmp(id, "four")) return &sys_four_plain;
 return NULL;
}

static int shared_hk[2] = {2, 3};
static uint32_t combo_masks[8];
static const char *const combo_names[8] = {
 "off", "X", "SELECT+R", "SELECT+L", "L+R", "START+SELECT", "Y", "ZL+ZR"
};
int bb_settings_hotkey_get(int slot) { return shared_hk[slot]; }
void bb_settings_hotkey_cycle_filtered(int slot, int dir, bool (*clashes)(void *, unsigned), void *ctx)
{
 int start = shared_hk[slot];
 do {
  shared_hk[slot] = (shared_hk[slot] + 8 + dir) % 8;
 } while (shared_hk[slot] != start && clashes(ctx, combo_masks[shared_hk[slot]]));
}
void bb_settings_hotkey_default(int slot) { shared_hk[slot] = slot ? 3 : 2; }
uint32_t input_hotkey_mask(int slot) { return combo_masks[shared_hk[slot]]; }
const char *input_hotkey_combo_name(int combo) { return combo_names[combo]; }

static const cd_services svc = {
 .profile_set = bb_profile_set, .profile_clear = bb_profile_clear,
 .speed_change = bb_controls_speed_change, .controls_warning = bb_controls_warning,
 .controls_row_shown = bb_controls_row_shown,
 .hotkey_get = bb_settings_hotkey_get, .hotkey_name = input_hotkey_combo_name,
};

static void check_legacy_systems(void)
{
 bb_controls c;
 uint32_t out[16], ta, tb, held;

 /* GBA: 2-face + shoulders, default X -> Pause, Old 3DS rewind hidden, New 3DS rewind shown. */
 bb_controls_open(&c, "gba", NULL, BB_OLD, keys, true);
 assert(c.shoulders && !c.four_face && c.speed_ff_row && !c.speed_rewind_row);
 assert(c.profile.value[CV_X] == 0 && c.profile.value[CV_Y] == 0);
 assert(c.profile.value[CV_L] == 3 && c.profile.value[CV_R] == 4);
 assert(c.profile.value[BB_CONTROL_PAUSE] == 1);
 assert(c.schema[CV_X].nvalues == 27);
 for (int t = CV_RETRO_X; t <= CV_RETRO_TURBO_Y; t++)
  assert(!bb_controls_target_available(&c, t));

 bb_controls_open(&c, "gba", NULL, BB_NEW, keys, true);
 assert(c.speed_ff_row && c.speed_rewind_row && !c.four_face);
 bb_controls_map(&c, out, &ta, &tb);
 assert(out[RETRO_DEVICE_ID_JOYPAD_A] == keys[CV_A] && out[RETRO_DEVICE_ID_JOYPAD_B] == keys[CV_B]);
 assert(out[RETRO_DEVICE_ID_JOYPAD_L] == keys[CV_L] && out[RETRO_DEVICE_ID_JOYPAD_R] == keys[CV_R]);
 assert(!out[RETRO_DEVICE_ID_JOYPAD_X] && !out[RETRO_DEVICE_ID_JOYPAD_Y]);
 assert(bb_controls_actions(&c, keys[CV_X], keys[CV_X], &held) == 1 && !held);

 /* GB: 2-face, no shoulders, Old + New 3DS rewind shown, default X -> Pause. */
 bb_controls_open(&c, "gb", NULL, BB_OLD, keys, false);
 assert(!c.shoulders && !c.four_face && c.speed_ff_row && c.speed_rewind_row);
 assert(c.profile.value[BB_CONTROL_PAUSE] == 1);
 assert(!c.profile.value[CV_L] && !c.profile.value[CV_R]);

 /* NES: 2-face, no shoulders, no speed rows, default X -> Pause. */
 bb_controls_open(&c, "nes", NULL, BB_OLD, keys, false);
 assert(!c.shoulders && !c.four_face && !c.speed_ff_row && !c.speed_rewind_row);
 assert(c.profile.value[BB_CONTROL_PAUSE] == 1);
}

static void check_four_face_snes(void)
{
 bb_controls c;
 control_view_t v;
 cv_action_t a;
 uint32_t out[16], ta, tb, held;

 /* Even when caller passes shoulders=false (as retro_ctr.c and settings_ui.c do),
  * system->control_shoulders + system->control_four_face enable shoulders and 4-face. */
 bb_controls_open(&c, "snes", NULL, BB_OLD, keys, false);
 assert(c.shoulders && c.four_face);
 assert(c.speed_ff_row && c.speed_rewind_row && c.speed_reserved);
 assert(bb_controls_rows_shown(&c) == BB_CONTROL_TOUCH - 2 + 2);
 assert(bb_controls_row_at(&c, bb_controls_rows_shown(&c) - 1) == BB_CONTROL_REWIND_ROW);

 bb_controls_open(&c, "snes", NULL, BB_NEW, keys, false);
 assert(c.shoulders && c.four_face && c.speed_ff_row && c.speed_rewind_row);
 assert(c.schema[CV_X].nvalues == CV_RETRO_TURBO_Y + 1);
 assert(c.profile.value[CV_A] == 1 && c.profile.value[CV_B] == 2);
 assert(c.profile.value[CV_X] == CV_RETRO_X && c.profile.value[CV_Y] == CV_RETRO_Y);
 assert(c.profile.value[CV_L] == 3 && c.profile.value[CV_R] == 4);
 assert(c.profile.value[BB_CONTROL_PAUSE] == 0); /* Off by default: no conflict with X */

 /* Map and verify A/B/X/Y/L/R all reach libretro joypad, and X does NOT pause. */
 bb_controls_map(&c, out, &ta, &tb);
 assert(out[RETRO_DEVICE_ID_JOYPAD_A] == keys[CV_A]);
 assert(out[RETRO_DEVICE_ID_JOYPAD_B] == keys[CV_B]);
 assert(out[RETRO_DEVICE_ID_JOYPAD_X] == keys[CV_X]);
 assert(out[RETRO_DEVICE_ID_JOYPAD_Y] == keys[CV_Y]);
 assert(out[RETRO_DEVICE_ID_JOYPAD_L] == keys[CV_L]);
 assert(out[RETRO_DEVICE_ID_JOYPAD_R] == keys[CV_R]);
 assert(!ta && !tb);
 assert(bb_controls_actions(&c, keys[CV_X], keys[CV_X], &held) == 0 && (held & out[RETRO_DEVICE_ID_JOYPAD_X]));
 assert(bb_controls_actions(&c, keys[CV_Y], keys[CV_Y], &held) == 0 && (held & out[RETRO_DEVICE_ID_JOYPAD_Y]));

 /* Controls diagram view: X/Y/L/R shown, catalogue includes X & Y, directions include X & Y. */
 cd_view_retro(&v, &c);
 assert(v.ops->assigned(&v, CV_X, &a) && a.id == RETRO_DEVICE_ID_JOYPAD_X && !strcmp(a.label, "X"));
 assert(v.ops->assigned(&v, CV_Y, &a) && a.id == RETRO_DEVICE_ID_JOYPAD_Y && !strcmp(a.label, "Y"));
 assert(v.ops->assigned(&v, CV_L, &a) && a.id == RETRO_DEVICE_ID_JOYPAD_L && !strcmp(a.label, "L"));
 assert(v.ops->assigned(&v, CV_R, &a) && a.id == RETRO_DEVICE_ID_JOYPAD_R && !strcmp(a.label, "R"));
 assert(cv_count(&v, CV_A) == 20u); /* 12 game buttons + Pause + FF + FF Hold + Rewind + Save + Load + None + Default */
 bool dir_has_x = false, dir_has_y = false;
 unsigned dir_n = cv_count(&v, CV_UP);
 for (unsigned i = 0; i < dir_n; i++) {
  assert(cv_at(&v, CV_UP, i, &a));
  if (a.id == RETRO_DEVICE_ID_JOYPAD_X) dir_has_x = true;
  if (a.id == RETRO_DEVICE_ID_JOYPAD_Y) dir_has_y = true;
 }
 assert(dir_has_x && dir_has_y);

 /* Pause hotkey cycling skips X, Y, Select+R, Select+L; lands on L+R (5), then Start+Select (6). */
 cv_hotkey_t hk[CV_HK_COUNT];
 v.ops->hotkeys(&v, hk);
 assert(hk[CV_HK_PAUSE].present && !strcmp(hk[CV_HK_PAUSE].combo, "Off") && !hk[CV_HK_PAUSE].warning);
 assert(hk[CV_HK_FAST_FORWARD].present && hk[CV_HK_REWIND].present);
 assert(v.ops->hotkey_step(&v, CV_HK_PAUSE, 1));
 assert(c.profile.value[BB_CONTROL_PAUSE] == 5); /* L + R */
 assert(v.ops->hotkey_step(&v, CV_HK_PAUSE, 1));
 assert(c.profile.value[BB_CONTROL_PAUSE] == 6); /* Start + Select */
 bb_controls_map(&c, out, &ta, &tb);
 uint32_t start_sel = keys[CV_START] | keys[CV_SELECT];
 assert(bb_controls_actions(&c, start_sel, keys[CV_START], &held) == 1 && !held);
 assert(v.ops->hotkey_step(&v, CV_HK_PAUSE, 1));
 assert(c.profile.value[BB_CONTROL_PAUSE] == 0); /* back to Off */

 /* Turbo X and Turbo Y: assign, persist, reopen, and verify 3-on / 3-off cadence. */
 assert(cv_apply(&v, CV_ZL, CV_TURBO + RETRO_DEVICE_ID_JOYPAD_X));
 assert(cv_apply(&v, CV_ZR, CV_TURBO + RETRO_DEVICE_ID_JOYPAD_Y));
 bb_controls_open(&c, "snes", NULL, BB_NEW, keys, false);
 assert(c.profile.value[CV_ZL] == CV_RETRO_TURBO_X && c.profile.value[CV_ZR] == CV_RETRO_TURBO_Y);
 assert(v.ops->assigned(&v, CV_ZL, &a) && a.id == CV_TURBO + RETRO_DEVICE_ID_JOYPAD_X && !strcmp(a.label, "Turbo X"));
 assert(v.ops->assigned(&v, CV_ZR, &a) && a.id == CV_TURBO + RETRO_DEVICE_ID_JOYPAD_Y && !strcmp(a.label, "Turbo Y"));
 bb_controls_map(&c, out, &ta, &tb);
 assert((out[RETRO_DEVICE_ID_JOYPAD_X] & keys[CV_ZL]) && (out[RETRO_DEVICE_ID_JOYPAD_Y] & keys[CV_ZR]));
 for (int frame = 0; frame < 12; frame++) {
  uint32_t both = keys[CV_ZL] | keys[CV_ZR];
  assert(!bb_controls_actions(&c, both, frame ? 0 : both, &held));
  assert(!!(held & out[RETRO_DEVICE_ID_JOYPAD_X]) == (frame % 6 < 3));
  assert(!!(held & out[RETRO_DEVICE_ID_JOYPAD_Y]) == (frame % 6 < 3));
 }

 /* Swap X and Y, then reset_all restores X->X, Y->Y, Pause->Off. */
 assert(cv_apply(&v, CV_X, RETRO_DEVICE_ID_JOYPAD_Y));
 assert(c.profile.value[CV_X] == CV_RETRO_Y && c.profile.value[CV_Y] == CV_RETRO_X);
 assert(v.ops->reset_all(&v));
 bb_controls_open(&c, "snes", NULL, BB_NEW, keys, false);
 assert(c.profile.value[CV_X] == CV_RETRO_X && c.profile.value[CV_Y] == CV_RETRO_Y);
 assert(c.profile.value[CV_ZL] == 0 && c.profile.value[CV_ZR] == 0 && c.profile.value[BB_CONTROL_PAUSE] == 0);

 /* A 4-face system without speed controls allows Select+R for Pause. */
 bb_controls_open(&c, "four", NULL, BB_NEW, keys, false);
 assert(c.four_face && !c.shoulders && !c.speed_reserved && c.profile.value[BB_CONTROL_PAUSE] == 0);
 assert(bb_controls_change(&c, BB_CONTROL_PAUSE, 1));
 assert(c.profile.value[BB_CONTROL_PAUSE] == 3); /* Select + R */
 bb_controls_map(&c, out, &ta, &tb);
 uint32_t sel_r = keys[CV_SELECT] | keys[CV_R];
 assert(bb_controls_actions(&c, sel_r, keys[CV_R], &held) == 1 && !held);
}

int main(void)
{
 char dir[] = "control-four-face-XXXXXX";
 assert(mkdtemp(dir) && !chdir(dir));
 mkdir("sdmc:", 0700);
 mkdir("sdmc:/3ds", 0700);
 mkdir("sdmc:/3ds/BreadBox", 0700);
 combo_masks[1] = keys[CV_X];
 combo_masks[2] = keys[CV_SELECT] | keys[CV_R];
 combo_masks[3] = keys[CV_SELECT] | keys[CV_L];
 combo_masks[4] = keys[CV_L] | keys[CV_R];
 combo_masks[5] = keys[CV_START] | keys[CV_SELECT];
 combo_masks[6] = keys[CV_Y];
 combo_masks[7] = keys[CV_ZL] | keys[CV_ZR];
 bb_cd_svc = &svc;
 check_legacy_systems();
 check_four_face_snes();
 puts("control_view four_face: ok");
 return 0;
}
