#!/usr/bin/env python3
"""The Room's postcard board (postcards.inc postcards_board_art) on the shared sheet, through its own drawing code:
- with Continue and twelve slots, the foot line ("Toss slot 10? Press X again", "Save over ...", a notice) never
  overlaps any slot as drawn (tilt, lift and scale included), for every chosen slot;
- a tap anywhere on a slot as drawn (board coordinates: the sheet's tilt is undone by the input first), the lifted chosen one included, picks that slot (pc_hit uses the drawing's
  own transform), and a tap on bare cork picks none.
Uses the recording renderer of tests/postcards/harness.py (the card frames and the view matrix)."""
import sys
from harness import run

TEST = r'''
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
static int order[PC_CARDS];   /* card index of each recorded frame, in drawing order */
static int draw(int sel, int confirm) {
 v.sel = sel; v.confirm_delete = confirm == 1; v.confirm_replace = confirm == 2; v.saving = confirm == 2;
 for (int i = 0; i < PC_CARDS; i++) v.card[i].lift = i == sel ? 1.0f : 0.0f;
 nframes = nrects = ntexts = 0;
 postcards_board_art(&v);
 int n = 0;
 for (int i = 0; i < PC_CARDS; i++) if (i != sel) order[n++] = i;
 order[n++] = sel;
 return n;
}
int main(void) {
 th.look = BB_LOOK_ROOM;
 v.has_continue = true;
 for (int i = 0; i < PC_CARDS; i++) v.card[i].used = true;
 for (int sel = 0; sel < PC_CARDS; sel++) for (int confirm = 1; confirm <= 2; confirm++) {
  int n = draw(sel, confirm);
  if (nframes != n) { FAIL("sel %d: %d card frames drawn, %d expected", sel, nframes, n); continue; }
  const text_t *line = NULL;
  for (int i = 0; i < ntexts; i++) if (strstr(texts[i].s, confirm == 1 ? "Toss slot" : "Save over")) line = &texts[i];
  if (!line) { FAIL("sel %d: no confirmation line", sel); continue; }
  char full[64];
  snprintf(full, sizeof(full), confirm == 1 ? "Toss slot %d? Press X again" : "Save over slot %d? Press A again", sel + 1);
  if (strcmp(line->s, full)) FAIL("slot %d confirmation was cut: %s", sel + 1, line->s);
  box_t lb = text_screen(line);
  if (lb.x0 < 0 || lb.x1 > UI_BOTTOM_SCREEN_WIDTH || lb.y1 > BAR_TOP)
   FAIL("slot %d confirmation is off screen", sel + 1);
  for (int f = 0; f < nframes; f++) {
   float q[4][2]; quad(f, q); box_t cb = bounds(q);
   if (overlap(lb, cb)) FAIL("sel %d: \"%s\" [%.1f %.1f %.1f %.1f] over card %d [%.1f %.1f %.1f %.1f]",
                             sel, line->s, lb.x0, lb.y0, lb.x1, lb.y1, order[f], cb.x0, cb.y0, cb.x1, cb.y1);
   if (cb.y1 > BAR_TOP) FAIL("card %d under the bar", order[f]);
  }
  /* taps: points just inside each drawn card's corners and its middle; a later-drawn card covers earlier ones */
  for (int f = 0; f < nframes; f++) {
   float pts[5][2] = { { 1.5f, 1.5f }, { frame_w[f] - 1.5f, 1.5f }, { 1.5f, frame_h[f] - 1.5f }, { frame_w[f] - 1.5f, frame_h[f] - 1.5f }, { frame_w[f] / 2, frame_h[f] / 2 } };
   for (int p = 0; p < 5; p++) {
    float x, y; apply(frames[f], pts[p][0], pts[p][1], &x, &y);
    bool covered = false;
    for (int g = f + 1; g < nframes; g++) {
     float lx, ly; unapply(frames[g], x, y, &lx, &ly);
     if (lx >= 0 && lx <= frame_w[g] && ly >= 0 && ly <= frame_h[g]) covered = true;
    }
    if (covered) continue;
    int hit = pc_hit(&v, x, y);
    if (hit != order[f]) FAIL("sel %d: tap on card %d's point %d hits %d", sel, order[f], p, hit);
   }
  }
 }
 draw(0, 0);
 float x = UI_CARD_X + UI_CARD_W - 6, y = UI_PC_ROOM_LINE_Y - 2;
 if (pc_hit(&v, x, y) != -1) FAIL("bare paper picks a card");
 v.notice = "Continue is written for you when you leave the game.";
 v.notice_t = 1;
 nframes = nrects = ntexts = 0;
 postcards_top(&v);
 if (!help_message || strcmp(help_message, v.notice)) FAIL("long notice did not reach the shared help panel");
 if (failures) return 1;
 puts("Room postcard board PASS: the foot line never covers a slot; taps follow each card as drawn");
 return 0;
}
'''

code, out, err = run(TEST)
sys.stdout.write(out)
sys.stderr.write(err)
sys.exit(code)
