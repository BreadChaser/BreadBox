#!/usr/bin/env python3
"""The postcard board (postcards.inc postcards_board_art) through its own drawing code, on the side-bar page:
- one model for every system: a PlayStation session (no Continue card, Backups behind R) and a GBA session
  (Continue card) lay the strip and the twelve slots out identically, in the Room and in the list looks;
- four columns by three rows, every card whole inside the board, no two cards overlapping, every slot at least
  40 x 40 px (a finger), and every card clear of the strip;
- the question ("Toss postcard N? Press X again", "Save over postcard N? Press A again", in every look) is written in the strip, whole, for every slot;
- a tap anywhere on a card as drawn (the lifted chosen one included) picks that card (pc_hit uses the drawing's own
  transform), and a tap on bare cork picks none;
- the board draws the side-bar page once and every button of the view.
Uses the recording renderer of tests/postcards/harness.py (the card frames and the view matrix)."""
import sys
from harness import run

TEST = r'''
#include "../../overlays/backups/rows.h"
static int failures;
#define FAIL(...) do { printf("FAIL " __VA_ARGS__); printf("\n"); failures++; } while (0)
typedef struct { float x0, y0, x1, y1; } box_t;
static void quad(int f, float out[4][2]) {   /* card frame f's paper (0,0,w,h) on the screen */
 float pts[4][2] = { { 0, 0 }, { frame_w[f], 0 }, { 0, frame_h[f] }, { frame_w[f], frame_h[f] } };
 for (int i = 0; i < 4; i++) apply(frames[f], pts[i][0], pts[i][1], &out[i][0], &out[i][1]);
}
static box_t bounds(float q[4][2]) {
 box_t b = { 1e9f, 1e9f, -1e9f, -1e9f };
 for (int i = 0; i < 4; i++) { b.x0 = fminf(b.x0, q[i][0]); b.y0 = fminf(b.y0, q[i][1]); b.x1 = fmaxf(b.x1, q[i][0]); b.y1 = fmaxf(b.y1, q[i][1]); }
 return b;
}
static bool overlap(box_t a, box_t b) { return a.x0 < b.x1 && b.x0 < a.x1 && a.y0 < b.y1 && b.y0 < a.y1; }
static box_t text_screen(const text_t *t) {
 float x0, y0, x1, y1; box(t, &x0, &y0, &x1, &y1);
 float q[4][2] = { { x0, y0 }, { x1, y0 }, { x0, y1 }, { x1, y1 } };
 for (int i = 0; i < 4; i++) apply(t->m, q[i][0], q[i][1], &q[i][0], &q[i][1]);
 return bounds(q);
}
static pc_view v;
static void open_view(bool saving, bool continue_card) {
 memset(&v, 0, sizeof(v));
 v.saving = saving; v.has_continue = continue_card;
 for (int i = 0; i < PC_SLOTS; i++) v.card[i].used = true;
}
static void draw(int sel, int confirm) {
 v.sel = sel; v.confirm_delete = confirm == 1; v.confirm_replace = confirm == 2;
 for (int i = 0; i < PC_CARDS; i++) v.card[i].lift = i == sel ? 1.0f : 0.0f;
 nframes = nrects = ntexts = 0;
 postcards_board_art(&v);
}
int main(void) {
 /* Backups shares the board's value font. Keep full dates even at the larger text floor. */
 struct { char stamp[40]; const char *want; } ages[] = {
  {"Dec 15  14:16", "Dec 15"}, {"May 28  23:59", "May 28"},
  {"59 min ago", "59 min ago"}, {"11 h ago", "11 h ago"}, {"just now", "just now"}, {"-", "-"}
 };
 for (size_t i = 0; i < sizeof ages / sizeof *ages; i++) {
  char *age = ages[i].stamp;
  bool date = strstr(age, "  ") != NULL;
  sheet_age(age);
  if (strcmp(age, ages[i].want) || width(age, date ? UI_TEXT_FLOOR : UI_FONT_VALUE) > SHEET_AGE_WIDTH)
   FAIL("Backups age does not fit whole: %s", age);
 }
 float lay[2][2][PC_CARDS][5];   /* [look][system][card] x y w h tilt */
 for (int look = 0; look < 2; look++) {
  th.look = look ? BB_LOOK_PSX3D : BB_LOOK_ROOM;
  for (int saving = 0; saving < 2; saving++)
   for (int system = 0; system < 2; system++) {   /* 0: PlayStation (no Continue card), 1: GBA (Continue card) */
    open_view(saving, system);
    float bx, by, bw, bh; pc_board(&bx, &by, &bw, &bh);
    float strip_bottom = 0;
    for (int i = 0; i < PC_CARDS; i++) {
     float *l = lay[look][system][i];
     pc_layout(&v, i, &l[0], &l[1], &l[2], &l[3], &l[4]);
     if (i == PC_CONTINUE) strip_bottom = l[1] + l[3] / 2;
     else if (l[2] < 40 || l[3] < 40) FAIL("slot %d is %.0f x %.0f px: under a finger", i + 1, l[2], l[3]);
     if (l[0] - l[2] / 2 < bx || l[0] + l[2] / 2 > bx + bw || l[1] - l[3] / 2 < by || l[1] + l[3] / 2 > by + bh)
      FAIL("card %d is not whole inside the board", i);
    }
    for (int i = 0; i < PC_SLOTS; i++) {
     float *a = lay[look][system][i];
     if (a[1] - a[3] / 2 < strip_bottom) FAIL("slot %d reaches into the strip", i + 1);
     if (i / PC_SLOTS * 0 + (i % 4) != (int)((a[0] - lay[look][system][0][0]) / (lay[look][system][1][0] - lay[look][system][0][0]) + 0.5f))
      FAIL("slot %d is not in column %d", i + 1, i % 4);
     for (int j = i + 1; j < PC_SLOTS; j++) {
      float *b = lay[look][system][j];
      box_t x = { a[0] - a[2] / 2, a[1] - a[3] / 2, a[0] + a[2] / 2, a[1] + a[3] / 2 }, y = { b[0] - b[2] / 2, b[1] - b[3] / 2, b[0] + b[2] / 2, b[1] + b[3] / 2 };
      if (overlap(x, y)) FAIL("slots %d and %d overlap", i + 1, j + 1);
     }
    }
    if (lay[look][system][11][1] <= lay[look][system][0][1] || lay[look][system][3][0] <= lay[look][system][0][0]) FAIL("not 4 x 3");
    /* the page and its bar, once; the whole board is drawn */
    tag_draws = bar_draws = 0; nframes = nrects = ntexts = 0;
    th.look = look ? BB_LOOK_PSX3D : BB_LOOK_ROOM;
    v.nbar = 1;
    postcards_bottom(&v);
    if (tag_draws != !look) FAIL("wrong rail surface for look %d", look);
    if (bar_draws != 1 || bar_buttons != 1) FAIL("the side-bar page was drawn %d times with %d buttons", bar_draws, bar_buttons);
   }
  /* one model: a PlayStation and a GBA session lay out every card identically */
  for (int i = 0; i < PC_CARDS; i++) for (int k = 0; k < 5; k++)
   if (lay[look][0][i][k] != lay[look][1][i][k]) FAIL("look %d card %d: PlayStation and GBA differ (%.2f vs %.2f)", look, i, lay[look][0][i][k], lay[look][1][i][k]);
 }
 th.look = BB_LOOK_ROOM;
 open_view(false, true);
 for (int sel = 0; sel < PC_CARDS; sel++) for (int confirm = 0; confirm <= 2; confirm++) {
  if (confirm && sel >= PC_SLOTS) continue;
  draw(sel, confirm);
  /* every slot is drawn, the strip is a card only while it is asked or has something to show */
  if (nframes < PC_SLOTS) { FAIL("sel %d: %d card frames, %d slots", sel, nframes, PC_SLOTS); continue; }
  if (confirm) {
   float sx, sy, sw, sh, st; pc_layout(&v, PC_CONTINUE, &sx, &sy, &sw, &sh, &st);
   float bx, by, bw, bh; pc_board(&bx, &by, &bw, &bh);
   char joined[160] = "";   /* every line written inside the strip, top to bottom: the question, whole */
   for (int i = 0; i < ntexts; i++) {
    box_t lb = text_screen(&texts[i]);
    if (lb.y0 < sy - sh / 2 || lb.y1 > sy + sh / 2) continue;
    if (*joined) strcat(joined, " ");
    strcat(joined, texts[i].s);
    if (lb.x0 < bx || lb.x1 > bx + bw) FAIL("slot %d question runs off the board", sel + 1);
   }
   char full[64];
   snprintf(full, sizeof(full), confirm == 1 ? "Toss postcard %d? Press X again" : "Save over postcard %d? Press A again", sel + 1);
   if (strcmp(joined, full)) FAIL("card %d question is not whole inside the strip: \"%s\"", sel + 1, joined);
  }
  /* taps: points just inside each drawn slot's corners and its middle; a later-drawn card covers earlier ones */
  const int base = nframes && frame_w[0] > 100;   /* the strip's own shadow comes first, while a question is asked */
  for (int f = base; f < nframes; f++) {
   float pts[5][2] = { { 3.5f, 3.5f }, { frame_w[f] - 3.5f, 3.5f }, { 3.5f, frame_h[f] - 3.5f }, { frame_w[f] - 3.5f, frame_h[f] - 3.5f }, { frame_w[f] / 2, frame_h[f] / 2 } };
   for (int p = 0; p < 5; p++) {
    float x, y; apply(frames[f], pts[p][0], pts[p][1], &x, &y);
    bool covered = false;
    for (int g = f + 1; g < nframes; g++) {
     float lx, ly; unapply(frames[g], x, y, &lx, &ly);
     if (lx >= 0 && lx <= frame_w[g] && ly >= 0 && ly <= frame_h[g]) covered = true;
    }
    if (covered) continue;
    int hit = pc_hit(&v, x, y);
    /* frames are in drawing order: every slot but the chosen one, then the chosen one */
    int k = f - base, card = sel >= PC_SLOTS ? k : k < PC_SLOTS - 1 ? (k < sel ? k : k + 1) : sel;
    if (hit != card) FAIL("sel %d: tap on card %d's point %d hits %d", sel, card, p, hit);
   }
  }
 }
 draw(0, 0);
 float bx, by, bw, bh; pc_board(&bx, &by, &bw, &bh);
 if (pc_hit(&v, bx + bw - 1, by + bh - 1) != -1) FAIL("bare cork picks a card");
 v.notice = "Continue is written for you when you leave the game.";
 v.notice_t = 1;
 nframes = nrects = ntexts = 0;
 postcards_top(&v);
 if (!help_message || strcmp(help_message, v.notice)) FAIL("long notice did not reach the shared help panel");
 /* Load opens even with no postcards. X is not a save shortcut here. */
 memset(&v,0,sizeof v);
 help_message=NULL;nframes=nrects=ntexts=0;
 postcards_top(&v);
 if(!help_message || strcmp(help_message,UI_PC_EMPTY_BOARD) || strstr(help_message,"Press X"))FAIL("missing empty board notice");
 v.backups=true;v.game="On quit";
 const char *groups[]={"Auto-saves","Game saves"};
 for(int g=0;g<2;g++){
  v.stamp=groups[g];nframes=nrects=ntexts=0;
  postcards_top(&v);
  int full=0;
  for(int i=0;i<ntexts;i++)if(!strcmp(texts[i].s,groups[g]) && texts[i].size>=UI_FONT_CONTEXT)full++;
  if(!full)FAIL("clipped backup title %s",groups[g]);
 }
 /* An empty strip never acts as the old Auto-saves link. */
 {
  float sx, sy, sw, sh, st;
  open_view(false, false); v.sel = 0;
  pc_layout(&v, PC_CONTINUE, &sx, &sy, &sw, &sh, &st);
  if (pc_hit(&v, sx, sy) != -1) FAIL("retired Auto-saves strip still accepts taps");
  open_view(false, true); v.sel = 0;
  if (pc_hit(&v, sx, sy) != -1) FAIL("a tap where a missing Continue card would be picks something");
  nframes = nrects = ntexts = 0; postcards_board_art(&v);
  for (int i = 0; i < nframes; i++) if (frame_w[i] > 100) FAIL("a strip was drawn with no Continue point");
  v.card[PC_CONTINUE].used = true; v.card[PC_CONTINUE].lift = 1.0f;
  if (pc_hit(&v, sx, sy) != PC_CONTINUE) FAIL("a tap on the Continue card finds no card");
 }
 if (failures) return 1;
 puts("postcard board PASS: one 4 x 3 model for PlayStation and GBA; questions in the strip; taps follow each card as drawn");
 return 0;
}
'''

code, out, err = run(TEST)
sys.stdout.write(out)
sys.stderr.write(err)
sys.exit(code)
