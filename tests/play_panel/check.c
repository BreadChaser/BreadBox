/* The pen play panel's app side (app/ui/play_panel.c) on the real frozen touch panel (app/ui/ui_play_controls.c)
 * and the real shared layout (modules/resident/r15_chrome.c): what each system and console shows, the labels
 * toggle, pressed states, touches on the bar, the corners, the tall boxes and the stick, mapped side slots,
 * and that only "Detailed" statistics still gets the original panel. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "bottom_dim.h"
#include "bb_system.h"
#include "play_panel.h"
#include "theme_assets.h"
#include "r15_screens.h"
#include "ui_play_controls.h"
#include "ui_style.h"

void __wrap_ui_play_draw(ui_play_controls *panel);
void __wrap_ui_play_poll(ui_play_controls *panel, input_contact_t contact);

/* ---- stubs: the player's toggles, the module's entry points (the real layout behind them), the original draw ---- */
static bool flat, pen = true, labels = true, right = false;
static bool counter_right;
void statsview_bar_side(bool on_right) { counter_right = on_right; }
static int real_draws, pen_draws;
static r15_play_panel drawn;
/* the real frame layout reads the player's settings through these */
int config_rail_side(void) { return right ? BB_THEME_RAIL_RIGHT : BB_THEME_RAIL_LEFT; }
int config_rail_labels(void) { return labels ? 1 : 0; }
static bool theme_frame_picture;   /* an SD theme that ships assets/btn_frame.png */
bool theme_assets_has_tex(bb_theme_tex_slot slot) { return theme_frame_picture && slot == BB_THEME_TEX_BTN_FRAME; }
static int style_reads;   /* how often the player's settings are resolved: never on an idle poll */
int config_button_style(void) { style_reads++; return flat ? -1 : pen ? R15_BTN_PREF_HAND : R15_BTN_PREF_CLEAN; }
/* PlayStation's offer policy (systems/ps1/ps1_play_marks.c), driven by the test */
static bool rewind_open = true, top_mapped = true;
bool ui_play_slot_offered(int slot, int symbol, bool new_model)
{
	if (symbol == 18) return rewind_open;   /* INPUT_REWIND_HOLD */
	return !(new_model && slot == 2) || top_mapped;
}
/* the dim wraps around the real poll wrapper: the setting is off here */
static int dim_on;
const bb_system_t *bb_session_system(void) { return NULL; }
int config_auto_dim(void) { return dim_on; }
bool config_auto_dim_for(const bb_system_t *sys) { (void)sys; return dim_on != 0; }
void __real_statsview_begin(const char *t) { (void)t; }
bool __real_statsview_redraw(int f) { (void)f; return false; }
bool statsview_draw_corner(void) { return false; }
/* the counter's four texts: number, tag, number, tag */
static int texts, names;
static struct { float x, y, room; char s[16]; } text_at[4];
void counter_text(float x, float y, float pixels, float room, bool align_right, const char *s);
void counter_text(float x, float y, float pixels, float room, bool align_right, const char *s)
{
	if (!strcmp(s, "BreadBox")) {   /* the name: outer corner, inside the pad, clear of the counter's half */
		names++;
		assert(room > 0 && (align_right ? x == 308 : x == 12) && y == 228);
		return;
	}
	assert(texts < 4 && pixels > 0 && room > 0 && !align_right);
	text_at[texts].x = x; text_at[texts].y = y; text_at[texts].room = room;
	snprintf(text_at[texts++].s, sizeof(text_at[0].s), "%s", s);
}
void __real_statsview_draw(void) {}
void __real_ui_game_notice(const char *t, bool a) { (void)t; (void)a; }
void bottom_dim_veil(void) {}
static bb_theme_pack room = { .bottom = { .button_style = BB_THEME_BTN_SKETCH, .rail_labels_default = true, .row_height = 26,
                                          .rule_offset_y = 34 } };
const bb_theme_pack *theme_pack_builtin(bb_theme_base base) { (void)base; return &room; }
static int layouts;   /* geometry built: once per model build, never per held poll */
void r15_play_panel_geometry(const r15_play_panel *p, r15_play_panel_geo *g) { layouts++; r15_play_panel_layout(p, g); }
void r15_play_panel_draw(const r15_play_panel *p) { drawn = *p; pen_draws++; }
void __real_ui_play_draw(ui_play_controls *p) { (void)p; real_draws++; }
const char *ui_play_mark_name(int symbol)
{
	static const char *const names[] = { "L2", "R2", "L3", "R3" };
	return symbol == 1 ? "Circle" : symbol >= 12 && symbol <= 15 ? names[symbol - 12] : "?";
}

static void touch(ui_play_controls *p, int x, int y, bool held, bool down)
{
	__wrap_ui_play_poll(p, (input_contact_t){x, y, held, down});   /* the real entry: idle exit, dim, pen panel or the original */
}
static void tap_down(ui_play_controls *p, int x, int y) { touch(p, x, y, true, true); }
static void lift(ui_play_controls *p) { touch(p, 0, 0, false, false); }

/* PlayStation on an Old 3DS: four corners around the stick, Faster (toggle) and Rewind in the side slots */
static ui_play_controls ps1_old(void)
{
	ui_play_layout l = {.new_model = false, .stick = true};
	for (int i = 0; i < 4; i++) l.slots[i] = (ui_play_slot){.symbol = 12 + i, .visible = true};
	l.slots[4] = (ui_play_slot){.visible = true, .action = PLAY_ACTION_FF_TOGGLE};
	l.slots[5] = (ui_play_slot){.visible = true, .action = PLAY_ACTION_REWIND_HOLD};
	ui_play_geometry(&l);
	ui_play_controls p = {0};
	ui_play_begin(&p, &l);
	lift(&p);
	return p;
}

static void test_ps1_old(void)
{
	ui_play_controls p = ps1_old();
	int pens = pen_draws, reals = real_draws;
	__wrap_ui_play_draw(&p);
	assert(pen_draws == pens + 1 && real_draws == reals);
	assert(drawn.ncells == 3 && !strcmp(drawn.cells[0].word, "Pause") && !strcmp(drawn.cells[1].icon, "ff") &&
	       !strcmp(drawn.cells[2].icon, "rewind") && drawn.labels && !drawn.mirrored);
	assert(drawn.pad == R15_PP_PAD_STICK && drawn.shown == 15u && drawn.stick && !strcmp(drawn.parts[1].word, "R2"));
	/* the Pause cell */
	tap_down(&p, 33, 33);
	assert(ui_play_take_menu(&p) && p.active < 0);
	lift(&p);
	/* R2 (top right corner): pressed while held, lit in the drawing, released on lift */
	tap_down(&p, 300, 20);
	assert(p.active == 1 && p.pressed && p.dirty);
	__wrap_ui_play_draw(&p);
	assert(drawn.parts[1].lit && !drawn.parts[0].lit);
	touch(&p, 300, 25, true, false);
	assert(p.active == 1 && !p.pressed);
	touch(&p, 80, 230, true, false);   /* slid onto L3: R2 lets go, L3 is not taken over */
	assert(p.active == -1);
	lift(&p);
	assert(p.owner == -1 && p.active == -1);
	/* the stick: held anywhere once it has it; full tilt is 35 px from the centre */
	tap_down(&p, 192, 120);
	assert(p.active == -1 && p.stick_x == 0 && p.stick_y == 0);
	touch(&p, 192 + 35, 120, true, false);
	assert(p.stick_x == (int)UI_PLAY_STICK_RANGE && p.stick_y == 0);
	touch(&p, 192, 120 - 200, true, false);
	assert(p.stick_x == 0 && p.stick_y == -(int)UI_PLAY_STICK_RANGE);
	__wrap_ui_play_draw(&p);
	assert(drawn.stick_held && drawn.stick_dy < -0.99f);
	touch(&p, 193, 121, true, false);   /* inside the dead zone: at rest */
	assert(p.stick_x == 0 && p.stick_y == 0);
	lift(&p);
	/* Faster (toggle): the cell under Pause; lit while fast forward runs */
	tap_down(&p, 33, 140);
	assert(p.active == 4 && p.pressed);
	lift(&p);
	ui_play_speed(&p, true);
	__wrap_ui_play_draw(&p);
	assert(drawn.cells[1].lit && !drawn.cells[2].lit);
	/* Rewind (hold) */
	tap_down(&p, 33, 158);
	assert(p.active == 5);
	lift(&p);
	/* outside the bottom edge */
	tap_down(&p, 33, 236);
	assert(p.active == -1 && p.owner == -1 && !ui_play_take_menu(&p));
	lift(&p);
	printf("PASS: PlayStation, Old 3DS: bar, corners, stick, speed cells\n");
}

/* A player who mapped both side slots to game buttons keeps them: the cells show the button's name and press its slot */
static void test_mapped_side_slots(void)
{
	ui_play_controls p = ps1_old();
	p.layout.slots[4] = (ui_play_slot){.symbol = 1, .visible = true};
	p.layout.slots[5] = (ui_play_slot){.symbol = 15, .visible = true};
	__wrap_ui_play_draw(&p);
	assert(drawn.ncells == 3 && drawn.cells[1].icon == NULL && !strcmp(drawn.cells[1].word, "Circle") &&
	       !strcmp(drawn.cells[2].word, "R3"));
	tap_down(&p, 33, 140);
	assert(p.active == 4 && p.pressed);   /* the same slot the original panel reported: the system maps it to Circle */
	lift(&p);
	/* one side slot hidden: the bar is two cells, still one group */
	p.layout.slots[4].visible = false;
	__wrap_ui_play_draw(&p);
	assert(drawn.ncells == 2 && !strcmp(drawn.cells[1].word, "R3"));
	tap_down(&p, 33, 140);
	assert(p.active == 5);
	lift(&p);
	printf("PASS: mapped side slots keep their bindings\n");
}

/* New 3DS: only what it lacks; the bar side and the labels toggle come from the player's settings */
static void test_ps1_new(void)
{
	ui_play_layout l = {.new_model = true, .left = true};   /* the player's in-game side: buttons on the left */
	l.slots[3] = (ui_play_slot){.symbol = 15, .visible = true};
	l.slots[4] = (ui_play_slot){.visible = true, .action = PLAY_ACTION_FF_HOLD};
	ui_play_geometry(&l);
	ui_play_controls p = {0};
	ui_play_begin(&p, &l);
	lift(&p);
	right = true; labels = false;
	__wrap_ui_play_draw(&p);
	assert(drawn.pad == R15_PP_PAD_TALL && drawn.shown == 2u && !strcmp(drawn.parts[1].word, "R3"));
	assert(!drawn.labels && drawn.mirrored && drawn.ncells == 2);
	tap_down(&p, 320 - 124, 200);   /* mirrored: the tall box sits left of the bar */
	assert(p.active == 3);
	lift(&p);
	tap_down(&p, 320 - 33, 33);
	assert(ui_play_take_menu(&p));
	lift(&p);
	right = false; labels = true;
	printf("PASS: PlayStation, New 3DS: one tall box, in-game side setting, labels off\n");
}

/* Nothing but Pause (GBA with no speed cells, a PlayStation game with no touch needs): a touch anywhere still pauses */
static void test_bar_alone(void)
{
	ui_play_layout l = {0};
	ui_play_controls p = {0};
	ui_play_begin(&p, &l);
	lift(&p);
	__wrap_ui_play_draw(&p);
	assert(drawn.ncells == 1 && drawn.pad == R15_PP_PAD_NONE);
	tap_down(&p, 250, 200);
	assert(ui_play_take_menu(&p));
	lift(&p);
	printf("PASS: bar alone\n");
}

/* Only "Detailed" statistics uses the original panel */
static void test_original_panel(void)
{
	ui_play_controls p = ps1_old();
	int before = pen_draws, reals = real_draws;
	pen = false;
	__wrap_ui_play_draw(&p);
	assert(real_draws == reals && pen_draws == before + 1);
	pen = true;
	p.layout.fps_mode = 2;
	__wrap_ui_play_draw(&p);
	assert(real_draws == reals + 1 && pen_draws == before + 1);
	assert(!play_panel_poll(&p, (input_contact_t){33, 33, true, true}));
	printf("PASS: Detailed keeps the original panel\n");
}

/* Only what exists is drawn and touchable */
static void test_visibility(void)
{
	/* a digital game: L2 and R2 only, no stick: two full columns */
	ui_play_controls p = ps1_old();
	p.layout.stick = false;
	p.layout.slots[2].visible = p.layout.slots[3].visible = false;
	__wrap_ui_play_draw(&p);
	assert(drawn.pad == R15_PP_PAD_STICK && drawn.shown == 3u && !drawn.stick);
	tap_down(&p, 80, 200);
	assert(p.active == 0 && !ui_play_take_menu(&p));
	lift(&p);
	tap_down(&p, 190, 118);   /* no stick: the corner reaches the centre */
	assert(p.active == 0);
	lift(&p);
	/* one corner set to Hide, stick on: its neighbour grows wide, the stick still answers */
	p = ps1_old();
	p.layout.slots[2].visible = false;
	__wrap_ui_play_draw(&p);
	assert(drawn.shown == 11u && drawn.stick);
	tap_down(&p, 80, 230);
	assert(p.active == 3);
	lift(&p);
	/* everything hidden, FPS off: PlayStation's pinned caller draws nothing; a touch anywhere pauses, as on trunk */
	ui_play_layout none = {0};
	none.slots[4] = (ui_play_slot){.visible = false};
	ui_play_begin(&p, &none);
	lift(&p);
	tap_down(&p, 250, 200);
	assert(ui_play_take_menu(&p));
	lift(&p);
	/* everything hidden, FPS on: the bar is drawn, so only its Pause cell pauses */
	none.fps_mode = 1;
	ui_play_begin(&p, &none);
	lift(&p);
	__wrap_ui_play_draw(&p);
	assert(drawn.ncells == 1 && drawn.pad == R15_PP_PAD_NONE);
	tap_down(&p, 250, 100);
	assert(!ui_play_take_menu(&p) && p.owner == -1);
	lift(&p);
	tap_down(&p, 33, 33);
	assert(ui_play_take_menu(&p));
	lift(&p);
	/* New 3DS: the preset "Touch top" (L3) is not offered, a mapped one is; Rewind only with its history open */
	ui_play_layout nl = {.new_model = true};
	nl.slots[2] = (ui_play_slot){.symbol = 14, .visible = true};
	nl.slots[3] = (ui_play_slot){.symbol = 15, .visible = true};
	nl.slots[5] = (ui_play_slot){.symbol = 18, .visible = true, .action = PLAY_ACTION_REWIND_HOLD};
	ui_play_begin(&p, &nl);
	lift(&p);
	top_mapped = false; rewind_open = false;
	__wrap_ui_play_draw(&p);
	assert(drawn.shown == 2u && drawn.ncells == 1);
	tap_down(&p, 124, 30);   /* the one box is R3, full height */
	assert(p.active == 3);
	lift(&p);
	top_mapped = true; rewind_open = true;
	__wrap_ui_play_draw(&p);
	assert(drawn.shown == 3u && drawn.ncells == 2 && !strcmp(drawn.cells[1].icon, "rewind"));
	/* GBA slots carry a word: never asked */
	rewind_open = false;
	ui_play_layout gl = {0};
	gl.slots[4] = (ui_play_slot){.label = "", .visible = true, .action = PLAY_ACTION_FF_TOGGLE};
	gl.slots[5] = (ui_play_slot){.label = "", .visible = true, .action = PLAY_ACTION_REWIND_HOLD};
	ui_play_begin(&p, &gl);
	lift(&p);
	__wrap_ui_play_draw(&p);
	assert(drawn.ncells == 3);
	rewind_open = true;
	printf("PASS: only what exists is drawn and touchable\n");
}

/* The outer corner stays a game key, including when L3 is the only pad. */
static void test_fps_corner(void)
{
	for (int style = 0; style < 3; style++)
	for (int side = 0; side < 2; side++)
	for (int newer = 0; newer < 2; newer++)
	for (int pads = 0; pads <= (newer ? 2 : 4); pads++)
	for (int stick = 0; stick <= !newer; stick++) {
		flat = style == 2;
		pen = style == 0;
		room.bottom.button_style = flat ? BB_THEME_BTN_FLAT : BB_THEME_BTN_SKETCH;
		right = side;
		ui_play_controls p = ps1_old();
		p.layout.new_model = newer;
		p.layout.stick = stick;
		p.layout.fps_mode = 1;
		for (int i = 0; i < 4; i++)
			p.layout.slots[i].visible = i == 2 ? pads >= 1 : i == 3 ? pads >= 2 : pads >= 3 + i;
		names = 0;
		__wrap_ui_play_draw(&p);
		assert(names == 1);
		assert(counter_right == side);
		tap_down(&p, side ? 16 : 302, 220);
		assert(!ui_play_take_stats(&p) && !ui_play_take_menu(&p));
		assert(p.active == (!pads ? -1 : side || pads == 1 ? 2 : 3));
		lift(&p);
		tap_down(&p, side ? 287 : 33, 220);
		assert(p.active == 5 && !ui_play_take_stats(&p));
		lift(&p);
	}
	flat = right = false;
	pen = true;
	room.bottom.button_style = BB_THEME_BTN_SKETCH;
}

/* Holding and releasing the stick at rest redraws it */
static void test_stick_redraw(void)
{
	ui_play_controls p = ps1_old();
	p.dirty = false;
	tap_down(&p, 192, 120);
	assert(p.owner == 7 && p.dirty);
	p.dirty = false;
	touch(&p, 192, 120, true, false);
	assert(!p.dirty);
	lift(&p);
	assert(p.dirty);
	__wrap_ui_play_draw(&p);
	assert(!drawn.stick_held);
	printf("PASS: stick ownership redraws\n");
}

/* No finger: the poll costs what trunk's does; the settings are resolved once per touch, not per poll */
static void test_idle_cost(void)
{
	ui_play_controls p = ps1_old();
	int before = style_reads;
	for (int i = 0; i < 1000; i++) lift(&p);
	assert(style_reads == before);
	tap_down(&p, 300, 20);
	assert(style_reads == before + 1);
	int built = layouts;
	for (int i = 0; i < 100; i++) touch(&p, 300, 20 + i % 3, true, false);
	lift(&p);
	assert(style_reads == before + 1 && p.owner == -1 && layouts == built);   /* held: no layout, no module call */
	tap_down(&p, 192, 120);
	built = layouts;
	for (int i = 0; i < 100; i++) touch(&p, 192 + i % 40, 120, true, false);   /* a captured stick */
	assert(layouts == built && p.owner == 7);
	lift(&p);
	printf("PASS: idle and held polls resolve no settings\n");
}

/* A touch on a dimmed screen only wakes it: nothing pressed, no Menu, until it lifts */
static void dim_now(void)
{
	bottom_dim_begin(true);
	bottom_dim_test_clock(BD_IDLE_MS + 1000);
	for (int i = 0; i < 4; i++) bottom_dim_tick();
	assert(g_bottom_dim.dimmed);
}

static void test_wake_touch(void)
{
	ui_play_controls p = ps1_old();
	dim_on = 1;
	static const int at[][2] = { {33, 33}, {33, 140}, {300, 20}, {192, 120} };   /* Pause, Faster, R2, the stick */
	for (int k = 0; k < 4; k++) {
		bottom_dim_test_clock(0);
		dim_now();
		p.dirty = false;
		tap_down(&p, at[k][0], at[k][1]);
		assert(!g_bottom_dim.dimmed && p.dirty);                         /* woken, redrawn */
		assert(!ui_play_take_menu(&p) && p.active == -1 && p.owner == -1 && !p.pressed);
		touch(&p, at[k][0] + 30, at[k][1], true, false);                  /* dragged: still nothing */
		assert(p.active == -1 && p.stick_x == 0 && p.owner == -1);
		lift(&p);
		tap_down(&p, at[k][0], at[k][1]);                                 /* the next touch works */
		if (k == 0) assert(ui_play_take_menu(&p));
		else if (k == 3) assert(p.owner == 7);
		else assert(p.active >= 0 && p.pressed);
		lift(&p);
	}
	dim_on = 0;
	bottom_dim_begin(false);
	printf("PASS: a wake touch only wakes\n");
}

/* A Hand-drawn SD theme with its own button picture: the menu bar keeps separate pictured buttons, play keeps the pen
 * panel, and GBA keeps its Faster / Rewind cells */
static void test_theme_picture_keeps_pen(void)
{
	theme_frame_picture = true;
	r15_frame_geo f;
	r15_frame_active(&f);
	assert(f.hand_drawn && !f.connected);
	assert(play_panel_pen(false));
	ui_play_layout gl = {0};   /* GBA's slots as gba_touch_begin_from_input installs them under the pen panel */
	gl.slots[4] = (ui_play_slot){.label = "", .visible = true, .action = PLAY_ACTION_FF_TOGGLE};
	gl.slots[5] = (ui_play_slot){.label = "", .visible = true, .action = PLAY_ACTION_REWIND_HOLD};
	ui_play_controls p = {0};
	ui_play_begin(&p, &gl);
	touch(&p, 0, 0, false, false);
	int pens = pen_draws;
	__wrap_ui_play_draw(&p);
	assert(pen_draws == pens + 1 && drawn.ncells == 3 && !strcmp(drawn.cells[1].icon, "ff"));
	tap_down(&p, 33, 140);
	assert(p.active == 4 && p.pressed);
	touch(&p, 0, 0, false, false);
	theme_frame_picture = false;
	printf("PASS: a theme's button picture keeps the pen play panel and GBA's speed cells\n");
}

static void test_clean_side(void)
{
	pen = false;
	for (int side = 0; side <= 1; side++) {
		right = side;
		ui_play_layout l = {.new_model = true, .left = !side};
		l.slots[4] = (ui_play_slot){.visible = true, .action = PLAY_ACTION_FF_TOGGLE};
		ui_play_controls p = {0};
		ui_play_begin(&p, &l);
		lift(&p);
		__wrap_ui_play_draw(&p);
		assert(drawn.mirrored == side && counter_right == side);
		tap_down(&p, side ? 287 : 33, 33);
		assert(ui_play_take_menu(&p));
		lift(&p);
		tap_down(&p, side ? 287 : 33, 235);
		assert(p.active == 4);
		lift(&p);
		assert(play_panel_pen(false));
	}
	ui_play_controls p = ps1_old();
	__wrap_ui_play_draw(&p);
	assert(drawn.mirrored && drawn.stick);
	tap_down(&p, 287, 33);
	assert(ui_play_take_menu(&p));
	lift(&p);
	right = false;
	pen = true;
}

static void test_bar_side(void)
{
	for (int system = 0; system < 4; system++)
	for (int newer = 0; newer <= 1; newer++)
	for (int side = 0; side <= 1; side++) {
		right = side;
		int x = side ? 287 : 33;
		if (system < 2) {   /* PlayStation symbols and GBA labels */
			ui_play_controls p = ps1_old();
			p.layout.new_model = newer;
			p.layout.stick = !system && !newer;
			if (system) {
				for (int i = 0; i < 4; i++) p.layout.slots[i].visible = false;
				p.layout.slots[4].label = "";
			}
			__wrap_ui_play_draw(&p);
			assert(drawn.mirrored == side && counter_right == side);
			tap_down(&p, x, 33);
			assert(ui_play_take_menu(&p));
			lift(&p);
			tap_down(&p, x, 140);
			assert(p.active == 4);
			lift(&p);
		} else {   /* Game Boy and NES share the bar-only runner */
			r15_play_panel m;
			r15_play_panel_geo g;
			play_panel_start(&m);
			play_panel_cell(&m, "ff", R15_ACT_ICON_FF, "Faster", false);
			r15_play_panel_layout(&m, &g);
			assert(r15_play_panel_hit(&m, &g, x, 33, NULL, NULL) == R15_PP_HIT_CELL);
			assert(r15_play_panel_hit(&m, &g, x, 140, NULL, NULL) == R15_PP_HIT_CELL + 1);
		}
	}
	right = false;
}

/* Every pixel belongs to one drawn rectangle, the stick cutout, or a defined margin. Compare with the production touch resolver. */
static void check_fill(const r15_play_panel *m)
{
	r15_play_panel_geo g;
	r15_play_panel_layout(m, &g);
	int count = __builtin_popcount(m->shown);
	for (int i = 0; i < 4; i++) {
		const r15_rect *q = &g.parts[i];
		if (!(m->shown & (1u << i))) { assert(!q->w); continue; }
		assert(q->w == (count == 1 || (count == 3 && !(m->shown & (1u << (i ^ 1)))) ? 248 : 124));
		assert(q->h == (count <= 2 ? 232 : 116));
	}
	for (int y = 0; y < 240; y++) for (int x = 0; x < 320; x++) {
		int u = m->mirrored ? 319 - x : x;
		bool inside = y >= 4 && y < 236;
		bool bar = inside && u >= 4 && u < 62;
		bool pad = inside && u >= 68 && u < 316 && count;
		int matches = 0, want = R15_PP_HIT_NONE;
		for (int i = 0; i < m->ncells; i++)
			if (r15_pp_in(&g.cells[i], x, y)) { matches++; want = R15_PP_HIT_CELL + i; }
		for (int i = 0; i < 4; i++)
			if (r15_pp_in(&g.parts[i], x, y)) { matches++; want = R15_PP_HIT_PART + i; }
		assert(matches == (bar || pad));
		int dx = x - (m->mirrored ? 128 : 192), dy = y - 120;
		if (m->stick && dx * dx + dy * dy <= 3600) want = R15_PP_HIT_STICK;
		assert(r15_play_panel_hit(m, &g, x, y, NULL, NULL) == want);
	}
}

static void test_fill(void)
{
	for (int system = 0; system < 4; system++)
	for (int newer = 0; newer <= 1; newer++)
	for (int side = 0; side <= 1; side++)
	for (int n = 1; n <= 3; n++)
	for (int stick = 0; stick <= (!system && !newer); stick++)
	for (int mask = 0; mask < (system >= 2 ? 1 : newer || system ? 4 : 16); mask++) {
		r15_play_panel m = {.mirrored = side, .ncells = n,
			.pad = system >= 2 ? R15_PP_PAD_NONE : newer ? R15_PP_PAD_TALL : R15_PP_PAD_STICK,
			.shown = mask, .stick = stick};
		check_fill(&m);
	}
}

/* The counter stays inside its half of the pad and below the lower corners' raised marks, on both sides. */
static void test_counter_fits(void)
{
	static const char *const want[] = { "120", "FPS", "400%", "Speed" };
	for (int side = 0; side <= 1; side++) {
		texts = 0;
		play_panel_counter("120 FPS", "400% speed", side);
		assert(texts == 4);
		r15_play_panel m = { .mirrored = side, .ncells = 2, .pad = R15_PP_PAD_STICK, .shown = 15, .stick = true, .counter = true };
		r15_play_panel_geo g;
		r15_play_panel_geometry(&m, &g);
		const r15_rect *corner = &g.parts[side ? 3 : 2];   /* the lower corner beside the bar */
		for (int i = 0; i < 4; i++) {
			assert(!strcmp(text_at[i].s, want[i]));
			assert(text_at[i].x > corner->x && text_at[i].x + text_at[i].room < corner->x + corner->w);
			assert(text_at[i].y < corner->y + corner->h);
			assert(text_at[i].y - R15_PP_FPS_PIXELS * 0.6f > g.cy + R15_PP_MARK_DY_FPS + 8);
		}
	}
}
#include "retro_touch.h"
static void test_cartridge(void)
{
 for(int newer=0;newer<2;newer++)for(int rw=0;rw<2;rw++){
  ui_play_controls p={0};
  bb_controls c={0};
  c.profile.value[BB_CONTROL_TOUCH+4]=CV_RETRO_FF;
  c.profile.value[BB_CONTROL_TOUCH+5]=CV_RETRO_REWIND;
  retro_touch_begin(&p,&c,newer,rw,0,false);
  __wrap_ui_play_draw(&p);
  assert(drawn.ncells==2+rw && !drawn.shown && !drawn.stick);
  assert(!strcmp(drawn.cells[1].word,"Faster"));
  if(rw)assert(!strcmp(drawn.cells[2].word,"Rewind"));
  unsigned slot=newer?2:0;
  c.profile.value[BB_CONTROL_TOUCH+slot]=1;
  retro_touch_begin(&p,&c,newer,rw,1,false);
  __wrap_ui_play_draw(&p);
  assert(drawn.counter && drawn.shown==1 && !strcmp(drawn.parts[0].word,"A"));
  tap_down(&p,125,45);
  assert(retro_touch_key(&p)==bb_touch_bit(slot) && p.pressed);
  touch(&p,125,50,true,false);
  assert(retro_touch_key(&p)==bb_touch_bit(slot) && !p.pressed);
  touch(&p,20,20,true,false);
  assert(!retro_touch_key(&p) && !p.menu);
  lift(&p);
  assert(!retro_touch_key(&p));
 }
}

int main(void)
{
	test_cartridge();
	test_fill();
	test_bar_side();
	test_clean_side();
	test_theme_picture_keeps_pen();
	test_wake_touch();
	test_visibility();
	test_fps_corner();
	test_counter_fits();
	test_stick_redraw();
	test_idle_cost();
	test_ps1_old();
	test_mapped_side_slots();
	test_ps1_new();
	test_bar_alone();
	test_original_panel();
	return 0;
}
