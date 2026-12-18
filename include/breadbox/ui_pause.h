// The pause card: CRT, hang tag, notebook card and the dim reveal (ui.c)
#pragma once
#include <3ds.h>
#include <stdbool.h>
#include <stdint.h>
#include "bb_settings.h"
#include "ui_style.h"
#include "ui_list.h"

void ui_pause_title(const char *title);
void video_game_box(float *box);   /* PS1: where the paused picture sits in a full-screen draw (x, y, w, h) */
void video_draw_game(void);        /* the paused PS1 picture, as the game draws it (menus: show_game false) */
/* The pause card (ui_style.h UI_CRT_*, UI_TAG_*, UI_CARD_*): the paused game in a CRT on the wall with its hang
 * tag (top screen), the menu on a notebook card (bottom screen). Colors are theme roles. */
#include "ui_desc_page.h"
typedef struct {
	const char *title;                    /* the tag's heading (wrapped over up to UI_TAG_TITLE_LINES lines) */
	const char *line[UI_TAG_LINES];       /* small lines under the rule; NULL ends the list */
	int hot;                              /* the line written in the stamp color, -1 none */
	const char *body;                     /* a sentence wrapped by width under the lines (UI_TAG_BODY_LINES) */
	float w;                              /* the tag's width, 0: UI_TAG_W */
} ui_tag_t;
/* A paper hang tag whose top-left is (x, y) on the top screen. Reusable for any info label. */
void ui_tag(const ui_tag_t *tag, float x, float y);
bool ui_tag_body_fits(const char *body, float w);   /* the whole sentence fits a tag w wide (0: UI_TAG_W) */
/* The top-screen description box (components/desc_box.inc): the selected row's description on a paper slip along the foot
 * of the top screen, in each look's paper, at screen depth; up to UI_DESC_LINES lines. type: an optional small line above
 * it (a cheat's code type, a row's tested-game notice). The hang tag is the game's alone. */
typedef struct {
	const char *text, *type;   /* the description (NULL: none for this row); a small line above it */
	int lines;                 /* lines the page reserves (its longest description, 1..UI_DESC_LINES; a long page text may name more): the box and the raised picture keep that height; 0: this text's own */
	bool typed;                /* the page has rows with a small line: the box keeps room for it */
	int cost;                  /* this value's speed cost, 0 none, 1 minor, 2 major: a highlighted note line under the text */
	const char *cost_text;     /* the note's words ("Slightly slower."); the words say minor/major too, colour is never the only signal */
	bool note;                 /* the page has values with a cost: the box keeps a line for the note */
	int page;                  /* a text longer than the box's lines shows lines*page.. : the caller turns the pages (never cut with an ellipsis) */
} ui_desc_t;
void ui_desc_note(const ui_desc_t *d, float x, float y, float w, uint32_t ink);   /* the cost note line (desc_note.c) */
#define UI_DESC_EXTRA_TYPED 1
#define UI_DESC_EXTRA_NOTE 2
#define UI_DESC_EXTRA(typed, note) (((typed) ? UI_DESC_EXTRA_TYPED : 0) | ((note) ? UI_DESC_EXTRA_NOTE : 0))
void ui_desc_box(const ui_desc_t *d);   /* with no text it still draws its empty ledge, so the raised picture has ground under it */
float ui_desc_height(int lines, int extra);   /* extra: UI_DESC_EXTRA_TYPED (small line above) | UI_DESC_EXTRA_NOTE (cost note under) */   /* the box's height: what the picture is raised by (ui_top_raise) */
int ui_desc_lines(const char *text);   /* lines the text takes in the box (at most UI_DESC_LINES) */
int ui_desc_total_lines(const char *text);   /* every line the text takes in the box, uncapped (pages = ceil(total / lines)) */
int ui_desc_lines_all(const char *text);   /* a long page text's lines (at most UI_DESC_PAGE_LINES) */
float ui_top_raised(void);   /* the raise now set: the 3D Room (drawn straight on the screen) lifts itself by it */
void ui_top_raise(float px);   /* raise the top-screen scene (and the paused game's CRT) by px; 0 puts it back */
bool ui_desc_fits(const char *text);   /* the text fits the box's UI_DESC_LINES lines */
/* Wall, CRT and tag. game_box: where the game puts its picture in a full-screen draw (x, y, w, h, NULL = the
 * whole screen); game() draws it and is moved and scaled into the glass. */
bool ui_pause_open(void);
bool ui_pause_close(void);
void ui_pause_frame(void);
extern u32 ui_resume_pending;
float ui_resume_sample(u32 state); /* one alpha for the whole present */
void ui_pause_motion(float progress); /* shared CRT, tag and card transition, 0 closed .. 1 open */
#define UI_SWAP_REMOTE (1u << 23) /* not a physical pad bit */
/* The swap mask names the keys that hand over to or from a game (launch, resume, quit): those dim out and back
 * in. Every other press acts on the frame it arrives, so a menu-to-menu swap passes UI_SWAP_MENU: no dim, no wait.
 * The gate still holds presses back while a game hand-over is dimmed. */
#define UI_SWAP_MENU 0u
u32 ui_swap_pause_keys(u32 keys);
u32 ui_swap_confirm_keys(u32 keys, u32 swap_mask); /* an ordinary dialog's confirm: not during a hand-over dim */
u32 ui_swap_confirm_keys_for(u32 keys, bool destructive, u32 swap_mask); /* destructive: A waits UI_GUARD_DESTRUCTIVE_TICKS; B passes at once */
void ui_swap_rearm(void); /* a destructive question turned a page: the page that commits is visible 560 ms before A counts */
/* The Continue question's guard (question_press.c): a press counts only if the player could see the card. The entry points
 * replace ui_swap_enter, ui_swap_keys and bb_save_continue_aside in the card's loop with the same signatures. */
void ui_question_open(void);
u32 ui_question_swap_keys(u32 keys, u32 swap_mask);
bool ui_question_aside(void);
bool ui_question_turn_pending(unsigned route);   /* the PlayStation card: replaces ui_page_turn_pending(PAGE_OLDER_BACK) */
u32 ui_motion_clock(void); /* the menus' millisecond clock (24 bits), for ui_guard_keys ages */
/* A screen moved its selection this poll (a step, a held key's repeat, L/R, a tap elsewhere): the keys without A,
 * and an A hand-over still closing is called off. Every menu, list, sheet and dialog applies it where it moves. */
u32 ui_moved(u32 keys);
u32 ui_swap_keys(u32 keys, u32 swap_mask); /* after touch hit testing; buffers edges */
void ui_swap_hold(void); /* confirmed app exit stays dim during its final glance */
void ui_swap_release(void); /* a held dim lifts: the reveal clock begins at the next presented frame */
void ui_swap_enter(void); /* reveal clock begins at the first destination frame */
void ui_swap_launch_cover(void);
void ui_swap_cover(void); /* finish the outgoing fade before synchronous work */
void ui_motion_shade(float alpha, int width);
void ui_pause_scene(const ui_tag_t *tag, const float *game_box, void (*game)(void *), void *ud);
void ui_pause_stamp(float k, const char *when);   /* the SAVED postmark on the paused picture: 0..1 fades it in, 0 none */
enum { UI_TONE_SOFT, UI_TONE_RED, UI_TONE_BLUE, UI_TONE_GREEN };
typedef struct {
	const char *label, *value;
	u8 icon, tone;
	bool dim;                             /* not available now: drawn faint (A still explains why) */
	bool arrows;                          /* left / right change the value: arrows around it */
	bool heading;                         /* a section heading: red margin ink, never selected */
	bb_setting_source source;             /* optional adapter-supplied provenance */
} ui_card_row_t;
typedef struct {
	const char *eyebrow, *eyebrow_right;  /* small red caps above the rule */
	const char *title;                    /* the card's heading (the game) */
	const char *notice;                   /* a line of red handwriting along the card's foot */
} ui_card_t;
/* The next ui_card_draw writes its notice in ink, not red: good news (the Updates card's
 * "BreadBox is up to date"). One draw only; a setter keeps ui_card_t (and pinned callers) as is. */
void ui_card_notice_calm(void);

void ui_card_update(flist_t *f, int sel, int n);
void ui_card_snap(flist_t *f, int sel, int n);   /* a new list under the cursor: the sheet at its place for sel, no motion */
void ui_card_readonly_scroll(flist_t *f, float top, int rows, bool dragging);
void ui_card_draw(const flist_t *f, int n, int sel, void (*row)(int, void *, ui_card_row_t *), void *ud, const ui_card_t *card);
void ui_card_mark_drawn(const flist_t *f, int n, int focus);
/* Room paper with a prose body or media in sheet coordinates. The caller
 * draws any action bar after the paper. */
int ui_room_card_text_lines(const char *text);
u32 ui_room_card_browser_input(const flist_t *f, int n, int *sel, u32 keys);
void ui_room_card_text(const char *title, const char *scope, const char *text, int page);
void ui_card_clip_columns(float x0, float x1);   /* while a sheet draws: only these columns show (a scrolling line) */
void ui_card_clip_sheet(void);                   /* the whole sheet again */
void ui_room_card_text_open(void);   /* a dialog or prose card opens: its sheet starts at its page, no slide */
bool ui_room_card_text_settled(void);   /* the prose sheet is at the page last asked for (true off the Room) */
void ui_room_card_message(const char *title,const char *scope,const char *text);
void ui_room_card_art(const char *title, void (*draw)(void *), void *ud);
// The notice's strip and the ruled line its text stands on (card_notice.c): the arguments of C2D_DrawRectSolid for the
// strip, then the line's colour.
void ui_card_notice_strip(float x, float y, float z, float w, float h, u32 color, u32 lines);
float ui_card_tilt(void);   /* the Room's cards lie turned by this (radians); the list looks' are straight */
void ui_card_touch(touchPosition *touch);   /* a touch turned back onto a tilted card */
void ui_card_turn(float cx, float cy);   /* turn the next drawing about (cx, cy) by ui_card_tilt() */
u32 ui_card_input(const flist_t *f, int n, int *sel, u32 keys);   /* the list's keys, touch on the card's own rows */
u32 ui_card_input_ends(const flist_t *f, int n, int *sel, u32 keys);   /* the same, the first and last rows stop */
u32 ui_card_input_from(const flist_t *f, int n, int first, int *sel, u32 keys);   /* the same; rows before first are read, never chosen */
bool ui_card_title_hit(const flist_t *f);                         /* the touch is on the current paper header */
bool ui_card_row_cut(const ui_card_row_t *r);                    /* the card cuts this focused row ("...") */
