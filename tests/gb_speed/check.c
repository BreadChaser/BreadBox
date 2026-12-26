/* Game Boy fast forward and rewind: the key rules (retro_speed.c) and the Button mappings page's FF / Rewind rows
 * (bb_controls.c), with the app's hotkey pairs modelled by a small list. Built with BB_RETRO_SPEED. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "control_runtime.h"
#include "retro_rewind.h"
#include "retro_speed.h"
#include "ui_format.h"

/* ---- the system registry and the app's hotkey pairs, as the shell has them ---- */
static bb_system_t gb_system = {.id = "gb", .fast_forward = true, .rewind = true, .controls = true};
static bb_system_t plain_system = {.id = "nes", .controls = true};
const bb_system_t *bb_system_by_id(const char *id)
{
	return !strcmp(id, "gb") ? &gb_system : !strcmp(id, "nes") ? &plain_system : NULL;
}
static uint32_t keys[BB_CONTROL_BUTTONS];
static uint32_t combos[8];
static const char *const combo_names[8] = {"off", "X", "SELECT+R", "SELECT+L", "L+R", "START+SELECT", "Y", "ZL+ZR"};
static int hotkeys[2] = {2, 3};
static int config_saves;
int bb_settings_hotkey_get(int slot) { return hotkeys[slot]; }
void bb_settings_hotkey_cycle_filtered(int slot, int dir, bool (*clashes)(void *, unsigned), void *context)
{
 int start = hotkeys[slot];
 do {
  hotkeys[slot] = (hotkeys[slot] + 8 + dir) % 8;
 } while (hotkeys[slot] != start && clashes(context, combos[hotkeys[slot]]));
 config_saves++;
}
void bb_settings_hotkey_default(int slot) { hotkeys[slot] = slot ? 3 : 2; config_saves++; }
uint32_t input_hotkey_mask(int slot) { return combos[hotkeys[slot]]; }
const char *input_hotkey_combo_name(int combo) { return combo_names[combo]; }

/* ---- the rewind history, as retro_speed.c sees it ---- */
static bool rw_active;
static int rw_steps_left, rw_next_result;   /* steps left; a forced result for the next step (0: none) */
static bb_state_result rw_state;
static unsigned rw_calls;
static bool rw_refuse_always;   /* the card never takes the game's save */
bool bb_rewind_active(void) { return rw_active; }
int bb_rewind_step(bb_state_result *r)
{
	rw_calls++;
	if (r)
		*r = rw_state;
	if (rw_refuse_always)
		return BB_REWIND_REFUSED;
	if (rw_next_result) {
		int v = rw_next_result;
		rw_next_result = 0;
		return v;
	}
	if (!rw_steps_left)
		return 0;
	rw_steps_left--;
	return 1;
}
static unsigned captures, resets;
void bb_rewind_capture(void) { captures++; }
void bb_rewind_reset(void) { resets++; }
size_t bb_rewind_bytes(void) { return 3 * 1024; }

#define SELECT keys[9]
#define L keys[4]
#define R keys[5]

static void speed_rules(void)
{
	uint32_t ff = SELECT | R, rw = SELECT | L, game;
	/* buttons still held when the game starts must be let go first */
	bb_speed_begin(ff, false);
	game = bb_speed_input(ff, ff, rw);
	assert(!bb_speed_ff() && game == ff);   /* blocked: no toggle, nothing taken from the game */
	game = bb_speed_input(0, ff, rw);
	assert(!bb_speed_ff() && !game);
	/* a press toggles on once; holding it does not toggle again; the pair's buttons do not reach the game */
	game = bb_speed_input(ff | keys[0], ff, rw);
	assert(bb_speed_ff() && game == keys[0]);
	game = bb_speed_input(ff | keys[0], ff, rw);
	assert(bb_speed_ff());
	bb_speed_input(0, ff, rw);
	assert(bb_speed_ff());   /* letting go keeps it on */
	bb_speed_input(ff, ff, rw);
	assert(!bb_speed_ff());   /* the next press toggles off */
	bb_speed_input(0, ff, rw);
	/* one button of the pair alone is the game's */
	game = bb_speed_input(R, ff, rw);
	assert(!bb_speed_ff() && game == R);
	game = bb_speed_input(SELECT, ff, rw);
	assert(!bb_speed_ff() && game == SELECT);
	bb_speed_input(0, ff, rw);
	/* rewind while held; it wins over fast forward and takes its buttons */
	bb_speed_input(ff, ff, rw);
	bb_speed_input(0, ff, rw);
	assert(bb_speed_ff());
	game = bb_speed_input(rw | keys[1], ff, rw);
	assert(bb_speed_rewinding() && !bb_speed_ff() && game == keys[1]);
	bb_speed_input(0, ff, rw);
	assert(!bb_speed_rewinding() && !bb_speed_ff());   /* and it ended fast forward for good, as on GBA */
	/* No rewind pair assigned: its buttons go to the game. */
	game = bb_speed_input(rw, ff, 0);
	assert(!bb_speed_rewinding() && game == rw);
	bb_speed_input(0, ff, rw);
	/* the pause card's Fast forward row starts it when the card closes; a held button waits for its release */
	bb_speed_ff_next();
	bb_speed_pause(keys[0]);
	game = bb_speed_input(keys[0], ff, rw);
	assert(bb_speed_ff() && game == keys[0]);
	bb_speed_pause(0);
	assert(!bb_speed_ff());   /* a close without the row ends fast forward */
	bb_speed_pause(rw);
	bb_speed_input(rw, ff, rw);
	assert(!bb_speed_rewinding());   /* still held from the menu */
	bb_speed_input(0, ff, rw);
	bb_speed_input(rw, ff, rw);
	assert(bb_speed_rewinding());
	bb_speed_input(0, ff, rw);
}

static void mapped_speed(void)
{
 bb_controls c;
 bb_controls_open(&c,"gb",NULL,BB_NEW,keys,false);
 uint32_t pad[16],a,b,h,x=keys[2],y=keys[3];
 c.profile.value[BB_CONTROL_PAUSE]=0;
 c.profile.value[2]=CV_RETRO_FF;
 c.profile.value[3]=CV_RETRO_FF_HOLD;
 c.profile.value[4]=CV_RETRO_REWIND;
 c.profile.value[5]=CV_RETRO_PAUSE;
 bb_controls_map(&c,pad,&a,&b);
 bb_speed_begin(0,false);
 for(unsigned i=0;i<2;i++) {
  assert(!bb_controls_actions(&c,x,i?0:x,&h) && !h);
  assert(!bb_speed_input(h,0,0) && bb_speed_ff());
 }
 assert(!bb_controls_actions(&c,L|y,L|y,&h) && !h);
 bb_speed_input(h,0,0);assert(bb_speed_rewinding() && !bb_speed_ff());
 assert(!bb_controls_actions(&c,y,0,&h) && !h);
 bb_speed_input(h,0,0);assert(!bb_speed_rewinding() && bb_speed_ff());
 assert(!bb_controls_actions(&c,0,0,&h) && !h);
 bb_speed_input(h,0,0);assert(!bb_speed_ff());

 /* The speed pair masks Pause and its down edge, leaving unrelated A. */
 uint32_t pair=R|SELECT;
 assert(!bb_controls_actions(&c,pair|keys[0],pair,&h));
 assert(bb_speed_input(h,pair,0)==keys[0] && bb_speed_ff());
 assert(!bb_controls_actions(&c,R,0,&h));
 assert(bb_controls_actions(&c,R,R,&h)==1);
 control_commands m={.save=x,.blocked=x};
 assert(!control_resolve(&m,&c,x,x,&h,0) && !h);
 assert(!control_resolve(&m,&c,x,0,&h,500) && !h);
 assert(!control_resolve(&m,&c,0,0,&h,501));
 assert(!control_resolve(&m,&c,x,x,&h,502));
 assert(!control_resolve(&m,&c,x,0,&h,1001));
 assert(control_resolve(&m,&c,x,0,&h,1002)==2);
 assert(!control_resolve(&m,&c,x,0,&h,1700));
 bb_speed_pause(0);
}

static void rewind_steps(void)
{
	bool restart = true;
	rw_active = false;
	assert(bb_speed_rewind_frame(&restart) == BB_SPEED_REWIND_OFF && !restart);   /* off: no step, the caller says why */
	rw_active = true;
	rw_steps_left = 2;
	/* one history step every third shown frame */
	assert(bb_speed_rewind_frame(&restart) == BB_SPEED_REWIND_STEPPED && rw_steps_left == 2);
	assert(bb_speed_rewind_frame(&restart) == BB_SPEED_REWIND_STEPPED && rw_steps_left == 2);
	assert(bb_speed_rewind_frame(&restart) == BB_SPEED_REWIND_STEPPED && rw_steps_left == 1);
	bb_speed_rewind_frame(&restart);
	bb_speed_rewind_frame(&restart);
	assert(bb_speed_rewind_frame(&restart) == BB_SPEED_REWIND_STEPPED && rw_steps_left == 0);
	bb_speed_rewind_frame(&restart);
	bb_speed_rewind_frame(&restart);
	assert(bb_speed_rewind_frame(&restart) == BB_SPEED_REWIND_END);   /* used up */
	/* a step that cannot load: failed, and a half-restored game says it must restart */
	rw_state = BB_STATE_PARTLY;
	rw_next_result = -1;
	bb_speed_rewind_frame(&restart);
	bb_speed_rewind_frame(&restart);
	assert(bb_speed_rewind_frame(&restart) == BB_SPEED_REWIND_FAILED && restart);
	rw_state = BB_STATE_OTHER;
	rw_next_result = -1;
	bb_speed_rewind_frame(&restart);
	bb_speed_rewind_frame(&restart);
	assert(bb_speed_rewind_frame(&restart) == BB_SPEED_REWIND_FAILED && !restart);
	/* the pause card's Rewind row: up to 18 steps, the count made, 0 none, -1 failed, restart when half-restored */
	rw_state = BB_STATE_OK;
	rw_steps_left = 40;
	assert(bb_speed_back() == 18 && rw_steps_left == 22);
	rw_steps_left = 5;
	assert(bb_speed_back() == 5);
	assert(bb_speed_back() == 0);
	rw_steps_left = 9;
	rw_next_result = -1;
	rw_state = BB_STATE_OTHER;
	assert(bb_speed_back() == -1);
	rw_next_result = -1;
	rw_state = BB_STATE_PARTLY;
	assert(bb_speed_back() == BB_SPEED_RESTART);
	rw_state = BB_STATE_OK;
	rw_active = false;
	assert(bb_speed_back() == 0);
	/* the card did not take the game's save: no step, and neither "as far as it goes" nor "nothing to rewind" (the card's notice stays) */
	rw_active = true;
	rw_refuse_always = true;
	rw_calls = 0;
	assert(bb_speed_back() == BB_SPEED_BACK_REFUSED && rw_calls == 1);   /* one try, not one failing flush for each of the steps */
	rw_refuse_always = false;
	rw_next_result = BB_REWIND_REFUSED;
	{bool restart;
	 for (int i = 0; i < 2; i++) bb_speed_rewind_frame(&restart);
	 rw_next_result = BB_REWIND_REFUSED;
	 assert(bb_speed_rewind_frame(&restart) == BB_SPEED_REWIND_REFUSED && !restart);}
	/* capture and reset reach the history */
	captures = resets = 0;
	bb_speed_capture();
	bb_speed_reset();
	assert(captures == 1 && resets == 1 && bb_speed_history_kib() == 3);

	/* Old snapshots represent half a second: keep the same rewind speed and pause jump. */
	bb_speed_begin(0, true);
	rw_active = true;
	rw_steps_left = 10;
	for (int i = 0; i < 8; ++i)
		assert(bb_speed_rewind_frame(&restart) == BB_SPEED_REWIND_STEPPED && rw_steps_left == 10);
	assert(bb_speed_rewind_frame(&restart) == BB_SPEED_REWIND_STEPPED && rw_steps_left == 9);
	assert(bb_speed_back() == 6 && rw_steps_left == 3);
}

static void mapping_rows(void)
{
	/* a system with the capabilities lists the two shared rows after the profile's, on the New 3DS */
	bb_controls c;
	bb_controls_open(&c, "gb", NULL, BB_NEW, keys, false);
	assert(c.speed_ff_row && c.speed_rewind_row && c.speed_reserved);
	assert(bb_controls_rows_shown(&c) == BB_CONTROL_TOUCH + 2);
	for (unsigned i = 0; i < BB_CONTROL_TOUCH; i++)
		assert(bb_controls_row_at(&c, i) == i);
	assert(bb_controls_row_at(&c, BB_CONTROL_TOUCH) == BB_CONTROL_FF_ROW);
	assert(bb_controls_row_at(&c, BB_CONTROL_TOUCH + 1) == BB_CONTROL_REWIND_ROW);
	assert(bb_controls_row_shared(BB_CONTROL_FF_ROW) && bb_controls_row_shared(BB_CONTROL_REWIND_ROW) && !bb_controls_row_shared(BB_CONTROL_LOAD));
	assert(!strcmp(bb_controls_label(&c, BB_CONTROL_FF_ROW), "FF keys") && !strcmp(bb_controls_label(&c, BB_CONTROL_REWIND_ROW), "Rewind keys"));
	assert(!strcmp(bb_controls_label(&c, 0), "A button"));
	/* the same choices and defaults as Settings > Customize: the app's pairs */
	assert(bb_settings_hotkey_get(0)==2 && bb_settings_hotkey_get(1)==3);
	config_saves = 0;
	assert(bb_controls_change(&c, BB_CONTROL_FF_ROW, 1) && config_saves == 1);
	assert(hotkeys[0] != 2 && hotkeys[1] == 3);
	assert(bb_controls_change(&c, BB_CONTROL_FF_ROW, -1) && hotkeys[0] == 2);
	assert(bb_controls_clear(&c, BB_CONTROL_FF_ROW) && hotkeys[0] == 2 && config_saves == 3);
	hotkeys[1] = 6;
	assert(bb_controls_clear(&c, BB_CONTROL_REWIND_ROW) && hotkeys[1] == 3);
	/* a profile row still clears through the profile */
	assert(bb_controls_change(&c, 0, 1) && bb_controls_clear(&c, 0));
	/* Select+L / Select+R belong to these keys by default: the three hotkeys cannot take them, as on the GBA page */
	c.profile.value[BB_CONTROL_PAUSE] = 3;   /* Select + R */
	assert(bb_controls_warning(&c, BB_CONTROL_PAUSE) && strstr(bb_controls_warning(&c, BB_CONTROL_PAUSE), "Reserved"));
	assert(bb_controls_change(&c, BB_CONTROL_PAUSE, 1) && c.profile.value[BB_CONTROL_PAUSE] == 5);   /* skips Select + L */
	/* a pair another hotkey of the page uses is a conflict, both ways; stepping a shared row skips such pairs */
	c.profile.value[BB_CONTROL_PAUSE] = 6;   /* Start + Select */
	hotkeys[0] = 5;
	assert(bb_controls_warning(&c, BB_CONTROL_FF_ROW) && strstr(bb_controls_warning(&c, BB_CONTROL_FF_ROW), "already"));
	hotkeys[0] = 4;   /* L + R: free */
	assert(!bb_controls_warning(&c, BB_CONTROL_FF_ROW));
	hotkeys[0] = 4;
	assert(bb_controls_change(&c, BB_CONTROL_FF_ROW, 1) && hotkeys[0] != 5 && !bb_controls_warning(&c, BB_CONTROL_FF_ROW));
	hotkeys[0] = 6;   /* Y */
	assert(bb_controls_change(&c, BB_CONTROL_FF_ROW, -1) && hotkeys[0] != 5);
	hotkeys[1] = 3;
	hotkeys[0] = 3;   /* both on one pair */
	assert(bb_controls_warning(&c, BB_CONTROL_FF_ROW) && bb_controls_warning(&c, BB_CONTROL_REWIND_ROW));
	/* the pause hotkey cannot take the pair FF uses either */
	hotkeys[0] = 1;   /* the FF pair is X */
	c.profile.value[BB_CONTROL_PAUSE] = 1;   /* pause on X: clashes with FF */
	assert(bb_controls_warning(&c, BB_CONTROL_PAUSE) && strstr(bb_controls_warning(&c, BB_CONTROL_PAUSE), "already"));
	hotkeys[0] = 2;
	c.profile.value[BB_CONTROL_PAUSE] = 1;
	/* Old 3DS: both speed rows are available. The physical ZL / ZR rows are hidden. */
	bb_controls_open(&c, "gb", NULL, BB_OLD, keys, false);
	assert(c.speed_ff_row && c.speed_rewind_row);
	assert(bb_controls_rows_shown(&c) == BB_CONTROL_TOUCH - 2 + 2);
	assert(bb_controls_row_at(&c, bb_controls_rows_shown(&c) - 1) == BB_CONTROL_REWIND_ROW);
	/* a system without the capabilities is exactly what it was: no extra rows, no reservation unless it asks */
	bb_controls_open(&c, "nes", NULL, BB_NEW, keys, false);
	assert(!c.speed_ff_row && !c.speed_rewind_row && !c.speed_reserved);
	assert(bb_controls_rows_shown(&c) == BB_CONTROL_TOUCH);
	assert(bb_controls_row_at(&c, BB_CONTROL_TOUCH - 1) == BB_CONTROL_LOAD);
	/* GBA's reservation still follows its own argument */
	bb_controls_open(&c, "nes", NULL, BB_NEW, keys, true);
	assert(c.speed_reserved && !c.speed_ff_row);
}

int main(void)
{
	char dir[] = "gb-speed-test-XXXXXX";
	assert(mkdtemp(dir) && !chdir(dir));
	mkdir("sdmc:", 0700);
	mkdir("sdmc:/3ds", 0700);
	mkdir("sdmc:/3ds/BreadBox", 0700);
	for (unsigned i = 0; i < BB_CONTROL_BUTTONS; i++)
		keys[i] = 1u << i;
	/* the pairs' masks, in the order of combo_names */
	combos[1] = keys[2];
	combos[2] = SELECT | R;
	combos[3] = SELECT | L;
	combos[4] = L | R;
	combos[5] = keys[8] | SELECT;
	combos[6] = keys[3];
	combos[7] = keys[6] | keys[7];
	mapped_speed();
	speed_rules();
	rewind_steps();
	mapping_rows();
	puts("gb-speed: ok");
	return 0;
}
