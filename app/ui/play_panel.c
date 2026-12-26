/* The dark in-game bottom screen, app side (play_panel.h).
 *
 * PlayStation and GBA keep their frozen touch panel (ui_play_controls.c: its slots, bindings and the
 * state the systems read: owner, active, stick, menu, stats, pressed). The link routes its drawing here (--wrap=ui_play_draw) and __wrap_ui_play_poll (bottom_dim_hooks.c)
 * asks play_panel_poll() first, so drawing and touches both come from one r15_play_panel built from
 * the same slots. Only Detailed statistics keeps the legacy panel. */
#include "play_panel.h"
#include "statsview.h"
#include "cold_code.h"
#include "r15_screens.h"
#include "ui_play_controls.h"
#include "ui_style.h"
#include <stdlib.h>
#include <string.h>

BB_MENU_OBJECT;

void __real_ui_play_draw(ui_play_controls *panel);

/* A system whose slots carry a binding id instead of a word names it here (weak: none needed). */
extern const char *ui_play_mark_name(int symbol) __attribute__((weak));

bool play_panel_pen(bool newer)
{
	(void)newer;
	return true;   /* all styles offer speed cells to the GBA adapter */
}

void play_panel_start(r15_play_panel *m)
{
	r15_frame_geo f;
	r15_frame_active(&f);
	*m = (r15_play_panel){ .mirrored = f.rail_side == BB_THEME_RAIL_RIGHT, .labels = f.show_labels };
	play_panel_cell(m, "pause", R15_ACT_ICON_PAUSE, "Pause", false);
}

int play_panel_cell(r15_play_panel *m, const char *icon, int glyph, const char *word, bool lit)
{
	if (m->ncells >= R15_PP_CELLS_MAX) return -1;
	m->cells[m->ncells] = (r15_pp_mark){ icon, glyph, word, lit };
	return m->ncells++;
}

#include "components/play_counter.inc"

/* ---- PlayStation / GBA: the frozen panel's slots as a play panel ---- */

enum { OWNER_MENU = 6, OWNER_STICK = 7 };   /* ui_play_controls.c's private owners */

typedef struct {
	r15_play_panel m;
	r15_play_panel_geo geo;            /* laid out once per build: a held finger is answered from it */
	int cell_slot[R15_PP_CELLS_MAX];   /* the ui_play slot behind each bar cell (-1: Pause) */
	int part_slot[R15_PP_PARTS];
	bool pen;                          /* the shared panel answers (else the original) */
	bool anywhere;                     /* nothing is drawn: a touch anywhere pauses, as on trunk */
} play_model;

/* A system whose slots carry a binding id (label NULL) says whether one is offered in play now: PlayStation's
 * Rewind only while its history is open. Weak: all are. */
extern bool ui_play_slot_offered(int slot, int symbol, bool new_model) __attribute__((weak));

static bool slot_shown(const ui_play_controls *p, int i)
{
	const ui_play_slot *s = &p->layout.slots[i];
	if (!s->visible) return false;
	return s->label || !ui_play_slot_offered || ui_play_slot_offered(i, s->symbol, p->layout.new_model);
}

/* The frozen GBA dispatcher consumes action. Its shared mappings carry
 * the icon in symbol so the speed engine sees only one press. */
static play_action_t slot_action(const ui_play_slot *s)
{
 return s->label && s->symbol ? (play_action_t)s->symbol : s->action;
}

static r15_pp_mark slot_mark(const ui_play_controls *p, int i, bool lit)
{
	const ui_play_slot *s = &p->layout.slots[i];
	switch (slot_action(s)) {
	case PLAY_ACTION_FF_TOGGLE:
	case PLAY_ACTION_FF_HOLD: return (r15_pp_mark){ "ff", R15_ACT_ICON_FF, "Faster", lit };
	case PLAY_ACTION_REWIND_HOLD: return (r15_pp_mark){ "rewind", R15_ACT_ICON_REWIND, "Rewind", lit };
	default: break;
	}
	const char *word = s->label && s->label[0] ? s->label : ui_play_mark_name ? ui_play_mark_name(s->symbol) : NULL;
	return (r15_pp_mark){ NULL, 0, word, lit };
}

/* What is shown and where: rebuilt when the panel is drawn and on each new touch, never on an idle poll. */
static void play_model_build(ui_play_controls *p, play_model *pm)
{
	r15_play_panel *m = &pm->m;
	play_panel_start(m);
	pm->pen = p->layout.fps_mode != 2;
	m->counter = p->layout.fps_mode == 1;
	if (!pm->pen && p->layout.new_model && p->layout.left != m->mirrored) {
		p->layout.left = m->mirrored;   /* legacy flag names the pad, opposite the bar */
		ui_play_geometry(&p->layout);
	}
	pm->cell_slot[PLAY_CELL_PAUSE] = -1;
	for (int i = 4; i < UI_PLAY_SLOTS; i++) {   /* the two side slots: the bar's speed cells (mappable on PlayStation) */
		if (!slot_shown(p, i) || m->ncells >= R15_PP_CELLS_MAX) continue;
		m->cells[m->ncells] = slot_mark(p, i, false);
		pm->cell_slot[m->ncells++] = i;
	}
	for (int k = 0; k < R15_PP_PARTS; k++) pm->part_slot[k] = -1;
	int first = p->layout.new_model ? 2 : 0;   /* New 3DS: only "Touch top" / "Touch bottom" */
	m->pad = p->layout.new_model ? R15_PP_PAD_TALL : R15_PP_PAD_STICK;
	m->stick = !p->layout.new_model && p->layout.stick;
	for (int i = first; i < 4; i++) {
		if (!slot_shown(p, i)) continue;
		m->shown |= (uint8_t)(1u << (i - first));
		m->parts[i - first] = slot_mark(p, i, false);
		pm->part_slot[i - first] = i;
	}
	if (!m->shown && !m->stick) m->pad = R15_PP_PAD_NONE;
	/* ui_play_visible()'s rule, kept here: calling that helper would link its out-of-line copy into the frozen
	 * ui_play_controls.o and move every function after it. PlayStation draws nothing at all then (its pinned caller
	 * skips the panel) unless the FPS counter is on; a touch anywhere then pauses, as on trunk. */
	bool any = p->layout.stick;
	for (int i = 0; i < UI_PLAY_SLOTS; i++) any |= p->layout.slots[i].visible;
	pm->anywhere = !any && p->layout.fps_mode == 0;
	r15_play_panel_geometry(m, &pm->geo);
}

/* The live states on the cached model: pressed cells and parts, fast forward, the stick. */
static void play_model_light(const ui_play_controls *p, play_model *pm)
{
	r15_play_panel *m = &pm->m;
	m->cells[PLAY_CELL_PAUSE].lit = p->owner == OWNER_MENU;
	for (int c = 1; c < m->ncells; c++) {
		int i = pm->cell_slot[c];
		m->cells[c].lit = p->active == i || (slot_action(&p->layout.slots[i]) == PLAY_ACTION_FF_TOGGLE && p->ff_lit);
	}
	for (int k = 0; k < R15_PP_PARTS; k++)
		if (pm->part_slot[k] >= 0) m->parts[k].lit = p->active == pm->part_slot[k];
	m->stick_held = p->owner == OWNER_STICK;
	m->stick_dx = (float)p->stick_x / UI_PLAY_STICK_RANGE;
	m->stick_dy = (float)p->stick_y / UI_PLAY_STICK_RANGE;
}

/* One model per session, on the heap (no static room): the poll reuses it while a finger is down. */
static play_model *cached BB_LATE_BSS;
static play_model *model_for(ui_play_controls *p, bool rebuild, play_model *fallback)
{
	if (!cached && (cached = malloc(sizeof(*cached))) != NULL) rebuild = true;
	play_model *pm = cached ? cached : fallback;
	if (rebuild || pm == fallback) play_model_build(p, pm);
	return pm;
}

void __wrap_ui_play_draw(ui_play_controls *p)
{
	play_model local, *pm = model_for(p, true, &local);
	statsview_bar_side(pm->m.mirrored);
	if (!pm->pen) {
		__real_ui_play_draw(p);
		return;
	}
	p->draws++;
	play_model_light(p, pm);
	play_panel_draw(&pm->m);
}

/* ui_play_poll's contract (owner, active, stick, menu, stats, pressed, dirty) on the pen panel's
 * geometry; the caller has already left on a settled idle poll. False: the original poll answers
 * ("Detailed" statistics). */
bool play_panel_poll(ui_play_controls *p, input_contact_t t)
{
	play_model local, *pm = model_for(p, t.down, &local);
	if (!pm->pen) return false;
	p->pressed = false;
	if (!t.held && !p->blocked && p->owner < 0) return true;
	int old = p->active, ox = p->stick_x, oy = p->stick_y, oowner = p->owner;
	p->active = -1;
	p->stick_x = p->stick_y = 0;
	if (!t.held) {
		p->owner = -1;
		p->blocked = false;
	} else if (!p->blocked && (t.down || p->owner >= 0)) {   /* a held finger that owns nothing: nothing to answer */
		/* Resolve the slot once, both for initial capture and a held key.
		 * Only the stick owner needs tilt, including outside the well. */
		if (t.down || p->owner < UI_PLAY_SLOTS) {
			int hit = r15_play_panel_hit(&pm->m, &pm->geo, (float)t.x, (float)t.y, NULL, NULL);
			int slot = -1;
			if (hit == R15_PP_HIT_STICK) slot = OWNER_STICK;
			else if (hit >= R15_PP_HIT_PART) slot = pm->part_slot[hit - R15_PP_HIT_PART];
			else if (hit == R15_PP_HIT_CELL + PLAY_CELL_PAUSE) slot = OWNER_MENU;
			else if (hit >= R15_PP_HIT_CELL) slot = pm->cell_slot[hit - R15_PP_HIT_CELL];
			if (t.down) {
				p->owner = pm->anywhere ? OWNER_MENU : slot;
				if (p->owner == OWNER_MENU) p->menu = true;
			}
			if (slot == p->owner && slot < UI_PLAY_SLOTS) p->active = slot;
		}
		if (p->owner == OWNER_STICK) {
			float dx, dy;
			r15_play_panel_tilt(&pm->geo, (float)t.x, (float)t.y, &dx, &dy);
			int x = (int)(dx * UI_PLAY_STICK_RANGE), y = (int)(dy * UI_PLAY_STICK_RANGE);
			if (x * x + y * y > UI_PLAY_STICK_DEAD_SQUARED) { p->stick_x = x; p->stick_y = y; }
		}
	}
	p->pressed = t.down && p->active >= 0;
	/* the stick's look follows its owner too: held at rest is yellow, released is grey */
	if (old != p->active || ox != p->stick_x || oy != p->stick_y || (oowner == OWNER_STICK) != (p->owner == OWNER_STICK))
		p->dirty = true;
	return true;
}
