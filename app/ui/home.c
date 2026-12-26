#include "bb_loading.h"
#include "app_version.h"
#include "ui_trace_views.h"
#include "ht_trace.h"
#include "ui_motion.h"
#include "share.h"
#include "bb_settings.h"
#include "app_policy.h"
// The room falls back to Simple if it cannot load.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include "theme.h"
#include "page_turn.h"
#include "page_present_alias.h"
#include "icons.h"
#include "ui_format.h"
#include "app_paths.h"
#include "app_log.h"
#include "app_config.h"
#include "settings_ui.h"
#include "doodle.h"
#include "last_picture.h"
#include "bb_platform.h"
#include "platform_video.h"
#include "dev_switches.h"
#include "app_input.h"
#include "ui_pause.h"
#include "ui.h"
#include "library.h"
#include "covers.h"
#include "uisound.h"
#include "libui.h"
#include "play_together.h"
#include "hand_styles.h"
#include "home.h"
#include "app_main.h"
#include "devtools.h"
#include "scene.h"
#include "menu_look.h"
#include "bb_registry.h"
#include "bb_save.h"
#include "bb_setup.h"
#include "bb_index.h"
#include "postcards.h"
#include "breadbox_formats.h"
#include "room.h"
#include "home_view.h"
#include "bb_update.h"
#include "breadbox_import.h"
#include "shelf.h"
#include "welcome.h"
#include "whatsnew.h"
#include "cold_code.h"
#include "place_cards.h"
#include "home_model.h"
#include "ui_words.h"
#include "list_look.h"
#include "home_presentation.h"
#include "r15_screens.h"
#include "welcome_card.h"
#include "bb_slot_ui.h"
#include "playlog.h"
int breadbox_systems_run(char *path, size_t len);

typedef struct { int id; } tile_t;

static u32 accent(int i, u8 a)
{
	return theme_alpha(theme()->accent[i & 3], a);
}
#define MENU_BG (theme()->surface)

// ---------------------------------------------------------------- state

static bool have_games;
static bool cont_ok;                 // a last game with a Continue auto-save
static u32 cont_saved;
static int cont_band;                // black rows above and below the game in the Continue picture
static const char *cont_stamp;       // the Continue game's system on the postcard's stamp
static C3D_Tex cont_tex;
static bool cont_tex_ok;
static C3D_Tex card_tex;             // the TV's picture on the home card (a GBA game's: it has no cont_tex)
static bool card_tex_ok;
static char continue_save[PATH_LEN], continue_title[PATH_LEN];
static char cont_path[PATH_LEN];

static int sel_id = -1;              // selected entry; the first one at start
static bool home_cold = true;        // the app's first main menu: the room fades up after its first frame
static int home_slot BB_MENU_DATA = 1; static __attribute__((unused)) bool home_slot_chosen BB_MENU_DATA = false; HOME_CONT_SLOT_VAR;   // a pill picked (folders builds; off: HOME_SLOT_SWITCH); the slot Home's Continue shows
static float clock_s, fade = 1, pop = 1, pop_v, title_t = 1;
static int title_for = -1;

static tile_t tiles[6];
static int ntiles;
static int picks[3], npicks;         // the Library tile's covers, chosen each start

void home_pick_covers(int picks[3], int *npicks);
static void pick_covers(void) { home_pick_covers(picks, &npicks); }

static const char *cont_title(void)
{
 if(cont_ok && continue_title[0])return continue_title;
	return g_cfg.last_game[0] ? g_cfg.last_game : g_cfg.last_game_state;
}

// Capture the existing legacy metadata without reading files. Both Continue
// implementations use this one compatibility boundary until typed resume refs.
static void cont_capture_prefix(char *out, size_t cap)
{
 out[0]=0;
	if (!g_cfg.last_game_state[0] || !g_cfg.last_game_path[0])
		return;
	char prefix[PATH_LEN];
	char name[401];
	snprintf(name, sizeof(name), "%.400s", g_cfg.last_game_state);
	bbp_path(prefix, sizeof(prefix), BBP_STATE_BASE, BBP_LOOSE(name), 0, NULL);
 snprintf(out,cap,"%s",prefix);
}

#include "home_continue.inc"

// Play together arrives with multiplayer (v0.6): until then the tile is not
// shown; the remaining home places stay available.
#define HOME_PLAY_TOGETHER 0

static void layout(void); /* shared presentation */

static int sel_index(void)
{
	for (int i = 0; i < ntiles; i++)
		if (tiles[i].id == sel_id)
			return i;
	return 0;
}

// The main menu is a 3D room (room.h). Each tile is a place in it
// (Continue the TV, Library the bookcase, Settings the scope, Play together the
// cushions, Share the coffee table); the tiles stay on the bottom screen.
// D-pad and L/R move the focus, A glides to the place, B glides back. Arriving
// opens the place's own screen; at the TV A continues, at the cushions left and
// right pick Host or Join.
static room_view room;
static int room_return = -1;   // left to this place's own screen: the next start glides back from it
static bool room_loading;          // the Library's screen is being built: the room shows a cue
#define ROOM_QUIT_PLACE (ROOM_BOARD + 1)   // the Quit tab's card: no place of the room
static bool room_quit_on;          // the bar's last tab, Quit, is the focus: no place picked out, no sign, the camera stays at the plain home view
static float room_intro = 1;       // 0..1 while the room comes up out of the dark at the app's start (1: not now)

static void room_sfx(const char *name)
{
	if (!strcmp(name, "focus")) sfx_play(SFX_MOVE);
	else if (!strcmp(name, "glide")) sfx_play(SFX_SELECT);
	else if (!strcmp(name, "back")) sfx_play(SFX_BACK);
}

static int place_of(int action)
{
	if (action == E_HOST || action == E_JOIN) action = E_TOGETHER;
	const bb_home_place *place = bb_home_find(action);
	return place && place->place >= 0 ? place->place : ROOM_SETTINGS;
}

static int tile_of(int place)
{
	for (int i = 0; i < ntiles; i++)
		if (place_of(tiles[i].id) == place)
			return i;
	return -1;
}

static BB_MENU_CODE void room_vertical(int step)
{
 const bb_home_place *current = bb_home_place_at(room.focus);
 int action = room_quit_on ? E_QUIT : current ? current->action : -1;
 const bb_home_place *next = bb_home_step(action, step, cont_ok);
 room_quit_on = next->action == E_QUIT;
 room.focus = room_quit_on ? ROOM_SHARE : next->place;
 sel_id = room_quit_on ? E_SHARE : next->action;
}

// The places in the bottom bar's order (Settings before Share); left / right
// and L / R go through them in this order too, each one a stop (Share was only below the
// bookcase on the map, so left / right never reached it)
static int room_next(int place, int step)
{
 return bb_home_neighbor(place,step,cont_ok);
}
static int room_tabs(int *place)
{
 return bb_home_room_places(place,ROOM_PLACES,cont_ok);
}
static BB_MENU_CODE int room_pos(int place, bool quit)
{
 int t[ROOM_PLACES],n=room_tabs(t),i=0;
 while(i<n&&t[i]!=place)i++;   /* the page's place in the bar, left to right (the place ids are not in bar order); the Quit tab is the last */
 return quit?n:i;
}
static BB_MENU_CODE void room_moved(int was)
{
 int now=room_pos(room.focus,room_quit_on);   /* the player moved to another page: it turns in toward the right, back toward the left, with its own sound */
 if(now!=was && !ui_page_navigate(now>was?PAGE_HOME_NEXT:PAGE_HOME_PREV))room_sfx("focus");
}
static void layout(void)
{
 ntiles=0;
 int n=bb_home_count(cont_ok);
 for(int i=0;i<n;i++) {
  const bb_home_place *p=bb_home_at(i,cont_ok);
  if(p->action!=E_QUIT)tiles[ntiles++]=(tile_t){p->action};
 }
}

// At a place that stays in the room: its actions (B back to the room on the left, A on the right).
static ui_button_t room_at_tv[] = { { KEY_B, NULL, UI_ICON_BACK, false }, { KEY_A, "Continue", UI_ICON_PLAY, false } };
static ui_button_t room_at_cushions[] = { { KEY_B, NULL, UI_ICON_BACK, false }, { KEY_DLEFT, "Host", UI_ICON_PADS, false },
	{ KEY_DRIGHT, "Join", UI_ICON_PADS, false }, { KEY_A, "Start", UI_ICON_OPEN, false } };
static ui_button_t room_at_wall[] = { { KEY_B, NULL, UI_ICON_BACK, false } };
static const ui_button_t *room_actions(int *n)
{
	int place = room.mode == ROOM_GO || room.mode == ROOM_AT ? room.place : -1;
	ui_button_t *actions = NULL;
	if (place == ROOM_CONTINUE) { *n = 2; actions = room_at_tv; }
	else if (place == ROOM_TOGETHER && HOME_PLAY_TOGETHER) { *n = 4; actions = room_at_cushions; }
	else if (place == ROOM_TOGETHER || place >= ROOM_PLACES) { *n = 1; actions = room_at_wall; }
	else *n = 0;
	if (actions) actions[0].label = theme_is_room() ? UI_ROOM_TITLE : UI_HOME_TITLE;
	return actions;
}

// The TV is where Continue lives: it shows where you left off (the Continue
// save's picture, else the last game's picture taken at quit), else that game's
// cover, else snow. Baked into a texture once, when it changes.
static int room_tv_cover = -1;   // the cover the TV waits for (covers load in the background)
static int cover_of(const char *path, const bb_system_t *s)   // s: found by the Continue worker
{
	if (!path || !path[0]) s = NULL;
	if (!s) return -1;
	int n = bb_system_library_count(s);
	for (int row = 0; row < n; row++) {
		bb_catalog_item it;
		memset(&it, 0, sizeof(it));
		if (s->shell && s->shell->catalog) {
			if (!s->shell->catalog(row, &it)) continue;
		} else {
			bb_entry e;
			if (!bb_index_get(s, row, it.path, sizeof(it.path), &e)) continue;
			it.cover_id = bb_system_cover_id(s, row);
		}
		if (!strcmp(it.path, path)) return it.cover_id;
	}
	return -1;
}

static char room_tv_key[300];   // what the TV shows now: made again only when it changes
static void room_tv(void)
{
	char key[sizeof(room_tv_key)];
	snprintf(key, sizeof(key), "%d|%d|%lu|%s", cont_ok, cont_tex_ok, (unsigned long)cont_saved, cont_ok ? cont_path : "");
	if (!strcmp(key, room_tv_key)) return;
	snprintf(room_tv_key, sizeof(room_tv_key), "%s", key);
	room_tv_cover = -1;
	if (card_tex_ok) video_gpu_idle();   // the last frame may still read the card's picture
	if (card_tex_ok) C3D_TexDelete(&card_tex);
	card_tex_ok = false;
	if (cont_ok && cont_tex_ok) {   // the PS1 Continue save's own picture
		static const Tex3DS_SubTexture thumb = { 256, 192, 0, 1, 1, 1 - 192 / 256.0f };
		if(continue_tv)room_scene_tv_upload(continue_tv,false);
		else room_scene_tv_tex(&cont_tex, &thumb);
		return;
	}
	// the last game's picture, at once: right after a quit the library may not know the
	// Continue game yet (cont_ok comes later), the picture taken at the quit is that game's
	if (continue_picture && continue_pixels) {
        if(continue_tv)room_scene_tv_upload(continue_tv,false);
        else room_scene_tv(continue_pixels);
        if(continue_card)card_tex_ok=room_scene_picture_upload(&card_tex,continue_card);
        return;
    }
	room_tv_cover = cont_ok ? cover_of(cont_path, continue_system) : -1;
	room_scene_tv(NULL);   // snow, until the cover has loaded (room_tv_poll)
}

static void room_tv_poll(int frame)
{
	room_scene_tv_poll();
	if (room_tv_cover < 0 || frame % 30) return;
	Tex3DS_SubTexture sub;
	C3D_Tex *t = covers_get(room_tv_cover, &sub);
	if (t) {
		room_scene_tv_tex(t, &sub);
		room_tv_cover = -1;
	}
}

// Your hands while Skin tone or Gloves is chosen in Settings: raised in front of
// the scope (picker_in, then picker_idle in a loop, picker_out when you move on).
static int picker_state;     // 0 none, 1 in / idle, 2 out
static double picker_t0;
static const hands_clip *room_picker(float *t)
{
	if (!room_show_hands) return NULL;
	const hands_file *f = room_hands_open() ? room_hands_file() : NULL;
	if (!f) return NULL;
	bool mitten = g_cfg.hand_glove == HAND_MITTENS;
	double now = (double)svcGetSystemTick() / SYSCLOCK_ARM11;   // seconds; double keeps the fractions
	bool want = settings_ui_hands_row();
	if (want && picker_state != 1) { picker_state = 1; picker_t0 = now; }
	if (!want && picker_state == 1) { picker_state = 2; picker_t0 = now; }
	if (!picker_state) return NULL;
	*t = (float)(now - picker_t0);
	if (picker_state == 2) {
		const hands_clip *out = hands_clip_named(f, "picker_out", mitten);
		if (!out || *t >= hands_clip_seconds(f, out)) { picker_state = 0; return NULL; }
		return out;
	}
	const hands_clip *in = hands_clip_named(f, "picker_in", mitten);
	float d = hands_clip_seconds(f, in);
	if (in && *t < d) return in;
	const hands_clip *idle = hands_clip_named(f, "picker_idle", mitten);
	if (!idle) return NULL;
	*t = fmodf(*t - d, hands_loop_seconds(f, idle));
	return idle;
}

static BB_MENU_CODE void home_look_camera(int at_place)
{
 bool uses_room = theme_is_room();
 room_view_init(&room, room_scene_camera_file(), place_of(sel_id), uses_room ? at_place : -1);
 room_pose wall;
 if (uses_room && shelf_wall_pose(&wall)) room_view_set_library(&room, &wall);
}

static BB_MENU_CODE bool room_start(void)
{
 bool ok = menu_look_apply(g_cfg.theme, MENU_LOOK_RESUME);
 if (!ok) menu_look_room_notice();
 if (!bb_platform_menu_running()) return false;
 room_tv_key[0] = 0;
 room_tv();
 boot_mark("TV picture");
 home_look_camera(room_return);
 room_return = -1;
 return true;
}

static PSX3D_COLD bb_home_picture home_list_picture(void)
{
 const bb_home_place *place=bb_home_place_at(room.focus);
 int action=room_quit_on ? E_QUIT : place ? place->action : E_LIBRARY;
 static char clean[BB_LIBRARY_TITLE],left_off[96],games[32];
 home_clean_title(cont_ok ? cont_title() : "",clean,sizeof(clean));
 left_off[0]=0;
#ifndef __3DS__
 static char when[64];
 when[0]=0;
#endif
 if(cont_saved) {
#ifndef __3DS__
  time_t saved=cont_saved;struct tm *tm=gmtime(&saved);
  if(!tm || !strftime(when,sizeof(when),"%b %d %Y %H:%M",tm))when[0]=0;
#endif
  char full[64];ui_format_when(full,sizeof(full),cont_saved);snprintf(left_off,sizeof(left_off),"Left off %s",full);
 }
 ui_format_games(games,sizeof(games),bb_system_total_shown());
 const bb_home_place *focused=bb_home_find(action);
 bb_home_picture picture={.action=action,.have_continue=cont_ok,
  .at_place=room.mode==ROOM_AT || room.mode==ROOM_GO,
  .picture=cont_tex_ok ? &cont_tex : card_tex_ok ? &card_tex : NULL,.picture_band=cont_band,
  .title=action==E_CONTINUE ? clean : focused ? focused->name : "",
#ifndef __3DS__
  .continue_title=clean,.continue_when=when,
#endif
  .games=games,.played=action==E_CONTINUE ? left_off : action==E_LIBRARY ? games : "",.covers=npicks};
 for(int i=0;i<npicks;i++)picture.cover[i]=picks[i];
 return picture;
}
static void draw_top(void *ud);
#ifdef __3DS__
static PSX3D_COLD int home_r15_room_input(u32 k)
{
	static const int tab_places[R15_HOME_TAB_COUNT] = { ROOM_CONTINUE, ROOM_LIBRARY, ROOM_SHARE, ROOM_SETTINGS };
	static const int tab_acts[R15_HOME_TAB_COUNT] = { E_CONTINUE, E_LIBRARY, E_SHARE, E_SETTINGS };
	int cur = R15_HOME_TAB_COLLECTION, thit = -1; bool chit = false; u32 tk = 0;
	for (int i = 0; i < R15_HOME_TAB_COUNT; i++) if (tab_places[i] == room.focus) { cur = i; break; }
	if (k & KEY_TOUCH) { touchPosition tp; hidTouchRead(&tp); tk = r15_home_touch_dispatch(cur, cont_ok, 0, (float)tp.px, (float)tp.py, &thit, &chit); k &= ~KEY_TOUCH; }
	r15_home_nav_result nav = r15_home_nav_step(cur, cont_ok, k, thit, tk);
	if (nav.quit) return E_QUIT;
	room_quit_on = false; room.focus = tab_places[nav.next_tab]; sel_id = tab_acts[nav.next_tab];
	if (nav.moved) {
		if (nav.next_tab != cur) room_sfx("focus");
		return -1;
	}
	if (nav.open_recent) { if (!home_continue_ready()) return -1; home_view_go(&room, ROOM_CONTINUE); if (!theme_is_room() || !ui_page_navigate(PAGE_HOME_PLACE)) room_sfx("glide"); return -1; }
	if (nav.trigger_rescan) { if (g_cfg.games_dir[0]) bb_index_start(g_cfg.games_dir, true); sfx_play(SFX_SELECT); return -1; }
	if (nav.open_settings) return E_SETTINGS;
	if (nav.open_share) return E_SHARE;
	if (!nav.activate) return -1;
	if (room.focus == ROOM_CONTINUE) {
		if (cont_ok) return E_CONTINUE;
		room.focus = ROOM_LIBRARY; sel_id = E_LIBRARY;
		home_view_go(&room, ROOM_LIBRARY); return E_LIBRARY;
	}
	if (room.focus == ROOM_SHARE) return E_SHARE;
	if (room.focus == ROOM_SETTINGS) return E_SETTINGS;
	home_view_go(&room, ROOM_LIBRARY); return E_LIBRARY;
}
#endif

static PSX3D_COLD int home_list_input(u32 *keys)
{
#ifdef __3DS__
 int r = home_r15_room_input(*keys);
 *keys = 0;
 return r;
#else
 u32 k=*keys;
 if(k&KEY_TOUCH) {
  touchPosition touch;hidTouchRead(&touch);bb_home_picture picture=home_list_picture();
  int action=list_look_home_hit(&picture,touch.px,touch.py);
  const bb_home_place *place=bb_home_find(action);
  if(place) { k|=KEY_A; room_quit_on=action==E_QUIT; if(!room_quit_on){room.focus=place->place;sel_id=action;} }
  k&=~KEY_TOUCH;
 }
 static const u32 pads[4]={KEY_DUP|KEY_CPAD_UP,KEY_DDOWN|KEY_CPAD_DOWN,KEY_DLEFT|KEY_CPAD_LEFT,KEY_DRIGHT|KEY_CPAD_RIGHT};
 for(int d=LIST_UP;d<=LIST_RIGHT;d++) {
  if(!(k&pads[d]))continue;
  bb_home_picture picture=home_list_picture();
  int action=list_look_home_move(&picture,d);
  const bb_home_place *place=bb_home_find(action);
  if(place){room_quit_on=action==E_QUIT;if(!room_quit_on){room.focus=place->place;sel_id=action;}room_sfx("focus");k=ui_moved(k);}   /* a step with A: the move only */
 }
 *keys=k&~(pads[0]|pads[1]|pads[2]|pads[3]|KEY_L|KEY_R);   /* PSX3D's main menu: no shoulder buttons */
 if((k&KEY_A) && !room_quit_on && (room.focus==ROOM_CONTINUE || room.focus==ROOM_LIBRARY))
  return room.focus==ROOM_CONTINUE ? E_CONTINUE : E_LIBRARY;
 return -1;
#endif
}

// The room's controls; returns the tile action to run now, or -1.
static int room_input(u32 k)
{
#ifndef __3DS__
 if(!theme_is_room() && room.mode==ROOM_HOME){int action=home_list_input(&k);if(action>=0)return action;}
#endif

	if (room.mode == ROOM_HOME) {
#ifdef __3DS__
		return home_r15_room_input(k);
#else
		static const u32 pads[4] = { KEY_DUP | KEY_CPAD_UP, KEY_DDOWN | KEY_CPAD_DOWN, KEY_DLEFT | KEY_CPAD_LEFT, KEY_DRIGHT | KEY_CPAD_RIGHT };
		int focus = room.focus;
		const int was = room_pos(room.focus, room_quit_on); const bool was_quit = room_quit_on;
		// left / right: the bar's order, every place a stop (Share too), Quit the last; the ends stop there.
		// The poster and the corkboard (room_walls.h) are seen from the room, not visited: nothing there
		// opens (deep UI test F02/F18), so the D-pad never takes the camera to them.
		if (k & KEY_X) { room_quit_on = false; room.focus = ROOM_SETTINGS; return E_SETTINGS; }
		if (k & KEY_Y) { room_quit_on = false; room.focus = ROOM_SHARE; return E_SHARE; }
		if (k & (KEY_DUP | KEY_DDOWN)) {
			room_vertical(k & KEY_DUP ? -1 : 1);
			room_moved(was);
			return -1;
		}
		if (room_quit_on) {   // the bar's last tab, Quit: A asks, any other way back to Share, a tap on the bar
			if (k & KEY_A) return E_QUIT;
			if (k & (pads[3] | KEY_R)) return -1;   // the last stop
			if (k & (pads[2] | KEY_L)) {
				room_quit_on = false;
				room_moved(was);
				return -1;
			}
			if (!(k & KEY_TOUCH)) return -1;
		}
		if (room_next(focus, 1) == -1 && (k & (pads[3] | KEY_R))) {   // past the last place (Share): the Quit tab
			room_quit_on = true;
			room_moved(was);
			return -1;
		}
		if ((k & pads[2]) && room_next(focus, -1) >= 0) focus = room_next(focus, -1);
		if ((k & pads[3]) && room_next(focus, 1) >= 0) focus = room_next(focus, 1);
		if ((k & KEY_L) && room_next(focus, -1) >= 0) focus = room_next(focus, -1);
		if ((k & KEY_R) && room_next(focus, 1) >= 0) focus = room_next(focus, 1);
		int tabs[ROOM_PLACES], ntabs = room_tabs(tabs), hit = ui_tabs_hit(ntabs + 1, k);
		if (hit == ntabs) {   // the Quit tab: tapped once it is the focus, tapped again it asks
			if (room_quit_on) return E_QUIT;
			room_quit_on = true;
			room_moved(was);
			return -1;
		}
		if (hit >= 0) {   // a tab: that place; tapped again, go there
			room_quit_on = false;
			if (tabs[hit] == focus && !was_quit) k |= KEY_A;   // tapped again, go there; from the Quit tab the first tap only goes back
			focus = tabs[hit];
		}
		const bool asked = focus != room.focus || was_quit != room_quit_on;   // the player's move; a place the library took away (no Continue now) moves the focus silently
		if (tile_of(focus) < 0) {
			focus = place_of(tiles[0].id);
			if (!asked) ui_page_navigate(PAGE_HOME_REFRESH);
		}
		if (focus != room.focus) {
			k = ui_moved(k);   // a step or a tap on another place, with A: the move only
			room.focus = focus;
		}
		if (asked) room_moved(was);   // the page turns: in toward the right, back toward the left
		if (place_of(sel_id) != focus)
			sel_id = tiles[tile_of(focus)].id;
		if (k & KEY_A) {
			if (room.focus == ROOM_SHARE) return E_SHARE;   // Share owns the continuous entry and B reversal
			if (room.focus == ROOM_SETTINGS) return E_SETTINGS;   // Settings owns entry, B reversal and the return glide
			home_view_go(&room, room.focus);
			if (room.focus == ROOM_LIBRARY) return E_LIBRARY;   // the Collection renders while the camera is still arriving
			if (!ui_page_navigate(PAGE_HOME_PLACE)) room_sfx("glide");
		}
		return -1;
#endif
	}
	if (room.mode == ROOM_GO && room.place != ROOM_LIBRARY && (k & KEY_B)) {
		home_view_back(&room);
		if (!ui_page_navigate(PAGE_PLACE_HOME)) room_sfx("back");
		return -1;
	}
	if (room.mode != ROOM_AT) return -1;
	int nact; const ui_button_t *act = room_actions(&nact);
#ifdef __3DS__
	if (room.place == ROOM_CONTINUE && (k & KEY_TOUCH)) {
		touchPosition tp; hidTouchRead(&tp); int pill = -1, rhit = -1;
		k = (k & ~KEY_TOUCH) | r15_continue_touch_dispatch(cont_ok, (float)tp.px, (float)tp.py, &pill, &rhit);
		if (R15_SAVE_SLOTS && HOME_SLOT_SWITCH && pill > 0 && home_continue_ready()) { home_slot = pill; R15_SLOT_PICKED(home_slot_chosen); sfx_play(SFX_TAB); return -1; }
	} else if (act && (k & KEY_TOUCH)) k = r15_bar_card_touch(act, nact, room.place == ROOM_TOGETHER && !HOME_PLAY_TOGETHER, 0, NULL, k);
	if (R15_SAVE_SLOTS && HOME_SLOT_SWITCH && room.place == ROOM_CONTINUE && (k & (KEY_L | KEY_R)) && home_continue_ready()) { if (home_slot < 1 || home_slot > R15_SLOT_PILL_COUNT) home_slot = 1; home_slot = (k & KEY_L) ? (((home_slot + R15_SLOT_PILL_COUNT - 2) % R15_SLOT_PILL_COUNT) + 1) : ((home_slot % R15_SLOT_PILL_COUNT) + 1); R15_SLOT_PICKED(home_slot_chosen); sfx_play(SFX_TAB); return -1; }
	if (R15_SAVE_SLOTS && room.place == ROOM_CONTINUE && (k & KEY_X) && home_continue_ready()) { bb_slot_ui_result picked = bb_slot_ui_open_game(continue_system ? continue_system->id : NULL, cont_path, continue_save, cont_title(), HOME_SLOT_SWITCH && home_slot_chosen ? home_slot : 0, false, R15_SLOTS_EARLIER(continue_system), draw_top); if (HOME_SLOT_SWITCH && picked >= BB_SLOT_UI_CHOSE_1 && picked <= BB_SLOT_UI_CHOSE_3) { home_slot = picked; R15_SLOT_PICKED(home_slot_chosen); } return -1; }
#else
	if (act) k = ui_bar_input(act, nact, k);
#endif
	if (k & KEY_B) {
		home_view_back(&room);
		if (room.place == ROOM_LIBRARY || !ui_page_navigate(PAGE_PLACE_HOME)) room_sfx("back");
		return -1;
	}
	switch (room.place) {
	case ROOM_CONTINUE:
		return (k & KEY_A) ? E_CONTINUE : -1;
	case ROOM_TOGETHER:
		if (!HOME_PLAY_TOGETHER) return -1;   // coming soon: A does nothing
		if ((k & (KEY_DLEFT | KEY_CPAD_LEFT)) && sel_id != E_HOST) { sel_id = E_HOST; room_sfx("focus"); }
		if ((k & (KEY_DRIGHT | KEY_CPAD_RIGHT)) && sel_id != E_JOIN) { sel_id = E_JOIN; room_sfx("focus"); }
		return (k & KEY_A) ? sel_id : -1;
	case ROOM_LIBRARY:
		return -1;
	case ROOM_SHARE:
		return E_SHARE;
#ifdef BB_UI_FIXTURES
	case ROOM_POSTER:
	case ROOM_BOARD:
		return -1;
#endif
	}
	return E_SETTINGS;
}

// Borrow this exact room, not a second camera or scene instance.
static void share_room_enter(void *ud) { home_view_go(ud, ROOM_SHARE); room_sfx("glide"); }
static void share_room_leave(void *ud) { home_view_back(ud); if (!ui_page_turns()) room_sfx("back"); }
static bool share_room_settled(void *ud)
{
 room_view *v = ud;
 return v->mode == ROOM_AT || v->mode == ROOM_HOME;
}
static void share_room_tick(void *ud, float dt)
{
 room_view *v = ud;
 if (v->mode == ROOM_BACK) v->invitation = fmaxf(0, v->invitation - dt / UI_MOTION_UI_S);
 if (v->mode != ROOM_AT && v->mode != ROOM_HOME) room_view_step(v, dt);
 if (v->mode == ROOM_GO || v->mode == ROOM_AT)
  v->invitation = v->mode == ROOM_AT ? 1 : ui_motion_ease((v->t - v->t0 - (UI_MOTION_CAMERA_S - UI_MOTION_UI_S)) / UI_MOTION_UI_S);
}
static void share_room_top(void *ud) { if(theme_is_room())room_scene_draw(ud,NULL,0);else list_look_backdrop(false); }
// Library, first visit: its shelves are built here (the cue is on screen), then the room glides back home after it.
static void room_to_library(void)
{
	shelf_build_now();
	room_return = ROOM_LIBRARY;
}

static bool no_title;
static void draw_top(void *ud); /* rendered by the shared home component */
static void draw_bottom(void *ud); /* rendered by the shared home component */

// behind Settings: the picture without its title (Settings' help panel goes there)
static __attribute__((noinline, section(".bb_menu.text.settings_top")))
void settings_top(void *ud)
{
	HT("covers get done"); covers_pump(); HT("covers pump done");
	title_t = 1;
	no_title = true;
	draw_top(ud);
	no_title = false;
}

// Settings borrows this room and camera through Share's neutral destination API.
static void settings_room_enter(void *ud){home_view_go(ud,ROOM_SETTINGS);room_sfx("glide");}
static void settings_room_leave(void *ud){home_view_back(ud);if(!ui_page_turns())room_sfx("back");}
static void settings_room_tick(void *ud,float dt)
{
 room_view *v=ud;
 if(v->mode!=ROOM_AT && v->mode!=ROOM_HOME)room_view_step(v,dt);
}
static void settings_room_top(void *ud){settings_top(ud);}
static BB_MENU_CODE void settings_room_look_changed(void)
{
 home_look_camera(-1);
 home_view_go(&room, ROOM_SETTINGS);
 if (theme_is_room()) {
  room.mode = ROOM_AT;
  room_tv_key[0] = 0;
  room_tv();
 }
}

// the room on the top screen: drawn straight on it at 1x on both models (video_room_plain)
static void room_plain(bool on)
{
	video_room_plain(on);
	ui_wants_plain = on;
}
// the room's own frames (not the dialogs over it): the Old 3DS draws them in 3D (video.c)
static void room_eyes(bool on) { ui_room_eyes = on && theme_is_room(); }

#ifdef BB_UI_FIXTURES
static __attribute__((noinline, section(".bb_menu.text.present_fixture_pace")))
void present_fixture_pace(void)
{
	room_pace_hook();   // frame pacing by moment (the log's "pace:" lines)
	room_pace_frame(room_intro < 1 ? "room boot" : room.mode == ROOM_HOME ? "room home" : room.mode == ROOM_AT ? (picker_state ? "room picker" : "room place") : "room glide");
}
#endif

#include "home_boot.inc"

static void present_with(void (*bottom)(void *))
{
 HT("present");
	ui_begin();
	if (room_intro < 1) room_intro = home_boot_progress();
#ifdef BB_UI_FIXTURES
	present_fixture_pace();
#else
	room_pace_hook();   // frame pacing by moment (the log's "pace:" lines)
	room_pace_frame(room_intro < 1 ? "room boot" : room.mode == ROOM_HOME ? "room home" : room.mode == ROOM_AT ? (picker_state ? "room picker" : "room place") : "room glide");
#endif
	room_plain(true);
	room_eyes(true);
	video_present_vsync(false, draw_top, bottom, NULL);
	room_eyes(false);
	room_plain(false);
}
static void present(void) { present_with(draw_bottom); }

// the library entry of a disc path (Play together > Host a game)
static void launch_info(const char *path, home_launch_t *out)
{
	for (int i = 0; i < library_count(); i++) {
		const game_t *g = library_get(i);
		for (int d = 0; d < g->ndiscs; d++)
			if (!strcmp(g->discs[d], path)) {
				snprintf(out->save, sizeof(out->save), "%s", g->cover_key);
				ui_copy_text(out->title, sizeof(out->title), g->title);
				return;
			}
	}
}

// Confirmed Quit uses the ordinary room loop for the final glance. Input, HOME
// and music continue to be serviced; no private presentation loop owns the GPU.
static u64 quit_tick;

// The Room's draw-on page (doodle.h): the whole bottom screen is one page ("home") once the room is up and
// nothing is turning away, quitting or asking to quit. Input runs before room_input; draw_bottom shows the layer.
static bool home_doodle_on(void) { return room_intro >= 1 && !quit_tick && !room_quit_on; }
static BB_MENU_CODE u32 home_doodle_keys(u32 k)
{
	static const doodle_page_draw home_page = { draw_top, draw_bottom, NULL, NULL };
	return doodle_page_input(k, "home", &home_page);
}

static bool welcome_live;   // home_run's room is up (bb_welcome_open uses it)
static PSX3D_COLD void leave(void)
{
	ui_page_turn_release(); welcome_live = false; bb_whatsnew_room(DEV_UI_NONE, false, NULL);
	doodle_release();   // the Room's page closes: its drawing's memory goes with it
	shelf_preload_end(false); // gameplay/Library/lifecycle takes over a pending pause
	room_pace_priority(false);   // back to the menus' usual priority (before a game too)
	aptSetHomeAllowed(true);
	music_play(false);
	ui_wants_3d = false;
	if (cont_tex_ok && gspHasGpuRight())
		C3D_TexDelete(&cont_tex);
	cont_tex_ok = false;
	if (card_tex_ok && gspHasGpuRight())
		C3D_TexDelete(&card_tex);
	card_tex_ok = false;
	room_tv_key[0] = 0;   // the next start makes the TV (and the card's picture) again
}

static void launch_leave(void)
{
    // Source actions (Continue, shelf launch or multiplayer) finish OUT before
    // handing over. A matching token reveals only when the game can draw.
    ui_swap_enter();
    leave();
}

// The first-launch welcome (welcome.h): its cards over this room, the camera visiting each place.
#include "home_welcome.inc"

// Play together screens (mp_ui.c, the multiplayer work) replace these.
static void soon_bottom(void *ud); /* shared presentation */

static void soon_top(void *ud); /* shared presentation */

static void coming_soon(const char *what)
{
	static const ui_button_t back = { KEY_B, "Back", 0, false };
	while (aptMainLoop()) {
 if(!gspHasGpuRight()){svcSleepThread(10000000LL);continue;}
 HT("loop");
		if (dev_tick(false) || dev_ui_pending())
			return;
		input_poll(); HT("input");
		u32 k = r15_bar_card_touch(&back, 1, false, 0, NULL, input_keys_down());
        k=ui_swap_keys(k,UI_SWAP_MENU);
		if (k & (KEY_B | KEY_A)) {
			sfx_play(SFX_BACK);
			return;
		}
		clock_s += 1.0f / 60.0f;
		music_update(); HT("music");
		ui_begin();
		video_present_vsync(false, soon_top, soon_bottom, (void *)what);
	}
}

__attribute__((weak)) void mp_host_run(void) { coming_soon("Host a game"); }
__attribute__((weak)) void mp_join_run(void) { coming_soon("Join a game"); }

enum { HOME_IDLE=-1, HOME_KEEP=-2 };
static PSX3D_COLD void home_publications(bool first_frame)
{
        HT("cont begin");
        if(cont_poll()) {
            HT("cont publish done");layout();pick_covers();HT("layout done");
            // the Continue postcard: the game in its own shape, its system on the stamp
            cont_band=continue_picture?bb_picture_band(continue_pixels):0;
            const bb_system_t *cont_system=cont_ok?continue_system:NULL;   // found by the Continue worker
            cont_stamp=cont_system?cont_system->short_name:NULL;
            u64 tv0=svcGetSystemTick();
            if(!continue_same || !room_tv_key[0] || (!card_tex_ok && !cont_tex_ok)) { room_tv_key[0]=0; room_tv(); }
            room_pace_add(ROOM_PACE_TV,svcGetSystemTick()-tv0);
        }
        HT("cont/layout/tv done");
        // Publish the grouped PS1 presentation when the shared snapshot settles.
        // Never rescan the ROM root with the legacy directory walker.
        if (g_cfg.games_dir[0]) {
            u64 l0 = svcGetSystemTick();
            static int laid_count = -1, since;
            if(bb_index_poll(true))shelf_library_changed();
            u64 l1 = svcGetSystemTick();
            have_games = home_refresh_game_list();
            // while a library is published game by game, the menu follows it twice a second
            // Continue is probed on entry/explicit actions, never on an index publication.
            if (laid_count != library_count() && (++since >= 30 || laid_count < 0)) {
                laid_count = library_count();
                since = 0;
                layout(); pick_covers();
                u64 v0 = svcGetSystemTick();
                room_tv();
                room_pace_add(ROOM_PACE_TV, svcGetSystemTick() - v0);
            }
            if (svcGetSystemTick() - l0 > SYSCLOCK_ARM11 / 125)   // over 8 ms: which part (the pace line only says "library")
                log_printf("home: library %.1f ms: poll %.1f, rest %.1f\n", (svcGetSystemTick() - l0) * 1000.0 / SYSCLOCK_ARM11,
                    (l1 - l0) * 1000.0 / SYSCLOCK_ARM11, (svcGetSystemTick() - l1) * 1000.0 / SYSCLOCK_ARM11);
            room_pace_add(ROOM_PACE_LIBRARY, svcGetSystemTick() - l0);
        }
        HT("index done");
        if(theme_is_room())room_scene_library_follow(false);   // the bookcase follows the library
        {
            // the Library is built in the background, one part per quiet frame at home, so
            // opening it is only the glide; its camera is the bookcase's wall view
            u64 p0 = svcGetSystemTick();
            if (!first_frame && room.mode == ROOM_HOME && !hidKeysHeld()) shelf_preload_step();
            else shelf_preload_end(true);
            room_pace_add(ROOM_PACE_PRELOAD, svcGetSystemTick() - p0);
            room_pose wall;
            if (shelf_wall_pose(&wall)) room_view_set_library(&room, &wall);
        }
 }
static PSX3D_COLD int home_action(int act,char *path,size_t len,home_launch_t *out)
{
		switch (act) {
		case E_CONTINUE: {   // changed while the press waited, or not the check it was made on: never start what the tile showed
			if (!HOME_CONT_SAME()) return HOME_KEEP;
            const char *save_name=continue_save,*title=continue_title;
			snprintf(path, len, "%s", cont_path);
			snprintf(out->save, sizeof(out->save), "%s", save_name);
			ui_copy_text(out->title, sizeof(out->title), title);
			out->resume = true; HOME_LAUNCH_SET(out, home_slot_chosen, home_slot, home_cont_slot);   // Save Slots: the slot Home shows
			room_return = ROOM_LIBRARY;   // after the game: the library, then back into the room from there
			shelf_continue_visit();
			bb_loading_begin(title,path);
			ui_swap_launch_cover();
			launch_leave();
			return HOME_PLAY;
        }
		case E_LIBRARY:
			shelf_new_visit();
			room_pose wall;
			bool was_room = theme_is_room();
			if (!was_room || shelf_wall_pose(&wall)) {   // continue with the same library controller
				const ui_destination entry = { .userdata = &room, .tick = settings_room_tick,
					.settled = share_room_settled, .draw_top = share_room_top };
				if (!ui_page_navigate(PAGE_COLLECTION_OPEN)) room_sfx("glide");
				int r = shelf_run_destination(path, len, was_room ? &entry : NULL SHELF_SLOT(&out->slot));
				ui_wants_3d = theme_is_room() && video_room_3d();
				if (r == 1) {
					room_return = ROOM_LIBRARY;   // after the game: its shelf, then the room
					launch_leave();
					return HOME_PLAY;
				}
				if ((r == 0 || r == 4) && !aptShouldClose() && was_room == theme_is_room() &&
				    (!was_room || shelf_scene_in_room())) {   // B or Start: glide home from where the camera is
					if (shelf_wall_pose(&wall)) room_view_set_library(&room, &wall);
					home_view_back(&room);   /* the main menu's card turns back in */
					log_printf("room: library returned, gliding home\n");
					music_play(true);
					covers_resume();
					return HOME_KEEP;
				}
				bool settings_folders = ui_page_turn_pending(PAGE_SETTINGS_FOLDERS);
				leave();
				if (settings_folders) ui_page_navigate(PAGE_SETTINGS_FOLDERS);
				return r == 2 ? HOME_FOLDERS : r == 0 && aptShouldClose() ? HOME_QUIT : HOME_AGAIN;   // Start closes the shelf: back in the room (only the system closing leaves)
			}
			room_loading = true;   // building the shelves blocks: leave the cue on screen first
			present();
			present();
			room_loading = false;
			room_to_library();
			leave();
			ui_page_navigate(have_games ? PAGE_COLLECTION_OPEN : PAGE_EMPTY_OPEN);
			return HOME_LIBRARY;
		case E_HOST:
		case E_JOIN:
			if (act == E_HOST)
				mp_host_run();
			else
				mp_join_run();
			if (mp_launch_request(path, len)) {
				launch_info(path, out);
				launch_leave();
				return HOME_PLAY;
			}
			if (dev_transition()) { leave(); return HOME_AGAIN; }
			home_view_back(&room);
			return HOME_KEEP;
		case E_SHARE: {
			const ui_destination destination = { &room, share_room_enter, share_room_leave, share_room_tick, share_room_settled, share_room_top };
			room_plain(true); room_eyes(theme_is_room());
			share_destination_run(&destination);
			room_eyes(false); room_plain(false);
			if (dev_transition()) { leave(); return HOME_AGAIN; }
			if (room.mode != ROOM_HOME) home_view_back(&room);
			return HOME_KEEP;
		}
			return HOME_KEEP;
		case E_QUIT: {
			ui_confirm_set_bg(draw_bottom, NULL);
			bool ok = ui_confirm_pick_exit("Quit BreadBox?", "Return to the HOME Menu?\nYour games and saves stay safe.", "Quit", "Cancel");
			ui_confirm_set_bg(NULL, NULL);
			if (ok) { quit_tick = svcGetSystemTick(); ui_swap_hold(); return HOME_KEEP; }
			room_pace_restart();
			return HOME_KEEP;
		}
		case E_SETTINGS: {
			bool was_room = theme_is_room();
			room_plain(true);   // the room (and your hands) behind Settings
			ui_destination scene={.userdata=&room,.enter=settings_room_enter,.leave=settings_room_leave,
				.tick=settings_room_tick,.settled=share_room_settled,.draw_top=settings_room_top};
			bb_settings_room_run(&scene, settings_room_look_changed);
			room_plain(false);
			if (!aptMainLoop()) { leave(); return HOME_QUIT; }   // HOME > Close inside Settings or About / Credits: nothing more to draw
			if (settings_ui_take_folders()) {   // Settings or Welcome > Games folder
				bool from_welcome = ui_page_turn_pending(PAGE_WELCOME_FOLDERS);
				leave();
				ui_page_navigate(from_welcome ? PAGE_WELCOME_FOLDERS : PAGE_SETTINGS_FOLDERS);
				return HOME_FOLDERS;
			}
			if (!was_room && theme_is_room()) { leave(); return HOME_AGAIN; }
			// Reset all settings keeps the last game; the library may have changed
            cont_request_refresh();
            layout();
			room_tv();
			home_view_back(&room);
			return HOME_KEEP;
		}
		}
 return HOME_IDLE;
}

int home_run(bool games, char *path, size_t len, home_launch_t *out)
{
	memset(out, 0, sizeof(*out));
	have_games = games;
	boot_mark("home");
	// Keep the published Continue state while the low-priority worker checks it.
	cont_request_refresh();
	layout();
	pick_covers();
	if (sel_id < 0 || sel_index() == 0)
		sel_id = tiles[0].id;
	title_for = -1;
	fade = 1;
	music_play(true);
	ui_wants_3d = true;
	if (!room_start()) { leave(); return HOME_QUIT; }
	room_pace_priority(true);
	room_pace_restart();   // back from a game or the Library: the time away is not a frame
	ui_wants_3d = theme_is_room() && video_room_3d();   // Old 3DS: the room in 3D at 30 fps (room3d=off: mono)
	fade = 0;                 // the room glides in instead
	boot_mark("room opened");
    breadbox_import_start(true);

	bool first_frame = true, setup_seen = false;
	if (home_cold) room_intro = 0;
	home_cold = false;
	covers_resume();
 int swap_act=-1;
 quit_tick=0;
	welcome_live = true;
	while (aptMainLoop() || bb_update_installing() || bb_update_committed()) {
 if(bb_update_committed())return HOME_QUIT;
 if(bb_update_installing() || bb_update_committed()){bb_update_install_frame();continue;}
 HT("loop");
		if (home_setup_frame(&setup_seen, &first_frame, present_with)) continue;

        home_publications(first_frame);
        if(bb_update_tick())return HOME_QUIT;
        if(bb_update_installing() || bb_update_committed()){bb_update_install_frame();continue;}
		HT("preload/dev begin");
#ifdef BB_UI_FIXTURES
        bool wall_camera_ready = theme_is_room() && room_intro >= 1 && room.mode == ROOM_HOME &&
                                 !quit_tick && welcome_resume < 0 && !bb_welcome_pending() && swap_act < 0;
        if (dev_tick_home(wall_camera_ready)) {
#else
        if (dev_tick(false)) {
#endif
			leave();
			return HOME_AGAIN;
		}
		HT("dev done");
        int screen = dev_ui_take();
#ifdef BB_UI_FIXTURES
        if (screen == DEV_UI_WALL_POSTER || screen == DEV_UI_WALL_BOARD) {
            room_quit_on = false;
            home_view_go(&room, screen == DEV_UI_WALL_POSTER ? ROOM_POSTER : ROOM_BOARD);
        }
#endif
        bool browse = bb_first_run_browse(welcome_resume < 0);
        bool first_run_hold = bb_first_run_hold(browse); bb_whatsnew_room(   /* the hold first: a wait that has run out cancels the automatic notes */screen, room_intro >= 1 && room.mode == ROOM_HOME && !quit_tick && !room_quit_on && !bb_welcome_pending(), present_with);

		if (screen == DEV_UI_LIBRARY) { leave(); return HOME_LIBRARY; }
		if (screen == DEV_UI_WELCOME && bb_welcome_open()) { leave(); ui_page_navigate(PAGE_WELCOME_FOLDERS); return HOME_FOLDERS; }
		input_poll(); HT("input");
        if(quit_tick) {
            float u=(float)(svcGetSystemTick()-quit_tick)/SYSCLOCK_ARM11/sw_quitturn;
            if(u>=1) {leave();return HOME_QUIT;}
            room_view_turn(&room,u);room_view_step(&room,1.0f/60.0f*video_ui_steps());
            fade=ui_motion_ease(u);music_update(); HT("music");present();continue;
        }
		u32 k = first_run_hold ? (input_keys_down(), 0u) : input_keys_down();
        if(k || screen != DEV_UI_NONE)shelf_preload_end(true);

		if (covers_home_frame()) continue;   // HOME: held back while the covers use the network (as in the Library)
		if (welcome_ready() && (!browse || (!k && !input_keys_held() && screen == DEV_UI_NONE))) {
			int w = welcome_run(welcome_resume >= 0 ? welcome_resume : 0, false); if (w == WELCOME_FOLDERS) { leave(); ui_page_navigate(PAGE_WELCOME_FOLDERS); return HOME_FOLDERS; }
			if (w == WELCOME_CLOSED) { leave(); return aptMainLoop() ? HOME_AGAIN : HOME_QUIT; }
			if (w == WELCOME_DONE) bb_whatsnew_room(DEV_UI_NONE, true, present_with);   // What's new at once, over the room still gliding back: no frame of Home between the two
			continue;
		}

		if (screen == DEV_UI_NONE && home_doodle_on()) k = home_doodle_keys(k);   // a tap on the pencil opens drawing (doodle.h)
		int act = HOME_CONT_GATE(room_input(k));   /* a Continue press waits for Continue's check */
		if (act >= 0 && act != E_LIBRARY && act != E_SETTINGS && act != E_SHARE)
			sfx_play(act == E_CONTINUE ? SFX_LAUNCH : SFX_SELECT);
        if(screen==DEV_UI_SETTINGS)act=E_SETTINGS;
        u32 swap_key=0;
        if(swap_act<0 && act==E_CONTINUE) {swap_act=act;swap_key=UI_SWAP_REMOTE;HOME_CONT_PRESS();}
        if(ui_swap_keys(swap_key,UI_SWAP_MENU)&UI_SWAP_REMOTE) {act=swap_act;swap_act=-1;}
        else if(swap_act>=0)act=-1;
        int action_result=home_action(act,path,len,out);
        if(action_result==HOME_KEEP)continue;
        if(action_result>=0)return action_result;

		int saves = bb_platform_saves(BB_SAVES_MENU);
		if (saves == BB_SAVES_CLOSE) break;
		if (saves == BB_SAVES_SUSPENDED) continue;
		music_update(); HT("music");
		const float dt = 1.0f / 60.0f * (float)video_ui_steps();   // 2 frames long on the Old's 30 fps room
		clock_s += dt;
		{
			u64 tv0=svcGetSystemTick();
			room_tv_poll((int)(clock_s * 60)); HT("tv poll");
			room_pace_add(ROOM_PACE_TV,svcGetSystemTick()-tv0);
			bool arrived = room_view_arrived(&room);
			room.nofocus = room_quit_on;   // Quit: nothing picked out, the plain home view
			room_view_step(&room, dt);
			if (!arrived && room_view_arrived(&room)) room_sfx("arrive");
		}
		int s = sel_index();
		if (title_for != s) {
			title_for = s;
			title_t = 0;
			pop = 0.9f;
			pop_v = 0;
		}
		ui_motion_settle(&pop, &pop_v, 1.0f, UI_MOTION_SETTLE_RATE, dt);
		if (title_t < 1) title_t = fminf(1, title_t + dt * 5);
		if (fade > 0) fade = fmaxf(0, fade - dt * 3);
		for (int i = 0; i < 5 && i < library_count(); i++)
			covers_get(i, NULL);
		for (int i = 0; i < npicks; i++)
			covers_get(picks[i], NULL);
		HT("covers get done"); covers_pump(); HT("covers pump done");
		present();
		if (first_frame) {
			first_frame = false;
			boot_mark("first frame");
			music_stream();   // the later thread reads the music now (the card was the room's until here)
		}

	}
	leave();
	return HOME_QUIT;
}

#ifdef __3DS__
static PSX3D_COLD void home_r15_draw_bottom(int place)
{
	r15_home_live_state st = { place == ROOM_CONTINUE ? R15_HOME_TAB_CONTINUE : place == ROOM_SHARE ? R15_HOME_TAB_SHARE : place == ROOM_SETTINGS ? R15_HOME_TAB_SETTINGS : R15_HOME_TAB_COLLECTION,
		cont_ok, continue_answered, home_slot, cont_tex_ok ? &cont_tex : card_tex_ok ? &card_tex : NULL, cont_title(), cont_stamp, continue_system ? continue_system->id : NULL, continue_save, cont_saved };
	r15_home_draw_live(&st);
}
#endif

#include "home_image.h"
void home_ui_state_save(bb_home_persist *o) { o->home_sel_id = sel_id; o->home_slot = home_slot; o->home_slot_chosen = home_slot_chosen; o->home_cold = home_cold; o->home_room_intro = room_intro; o->home_continue_pixels = continue_pixels; o->home_continue_pixels_fixed = continue_pixels_fixed; o->cont_ok = cont_ok; o->cont_saved = cont_saved; o->cont_band = cont_band; o->cont_picture = continue_picture; o->cont_answered = continue_answered; o->cont_same = continue_same; o->cont_asked = continue_asked; o->cont_key = continue_key; o->cont_snap = home_cont_snap; o->cont_shown = home_cont_shown; o->cont_press_snap = home_press_snap; o->cont_system = continue_system; snprintf(o->cont_path, sizeof(o->cont_path), "%s", cont_path); snprintf(o->cont_save, sizeof(o->cont_save), "%s", continue_save); snprintf(o->cont_title, sizeof(o->cont_title), "%s", continue_title); HOME_SLOTS_SAVE(o); }
void home_ui_state_restore(const bb_home_persist *i) { sel_id = i->home_sel_id; home_slot = i->home_slot; home_slot_chosen = i->home_slot_chosen; home_cold = i->home_cold; room_intro = i->home_room_intro; continue_pixels = i->home_continue_pixels; continue_pixels_fixed = i->home_continue_pixels_fixed; cont_ok = i->cont_ok; cont_saved = i->cont_saved; cont_band = i->cont_band; continue_picture = i->cont_picture; continue_answered = i->cont_answered; continue_same = i->cont_same; continue_asked = i->cont_asked; continue_key = i->cont_key; home_cont_snap = i->cont_snap; home_cont_shown = i->cont_shown; home_press_snap = i->cont_press_snap; continue_system = i->cont_system; cont_stamp = (cont_ok && continue_system) ? continue_system->short_name : NULL; snprintf(cont_path, sizeof(cont_path), "%s", i->cont_path); snprintf(continue_save, sizeof(continue_save), "%s", i->cont_save); snprintf(continue_title, sizeof(continue_title), "%s", i->cont_title); HOME_SLOTS_RESTORE(i); }
#include "components/home.inc"
