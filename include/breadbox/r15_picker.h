#pragma once
#include "r15_chrome.h"

enum { R15_PICK_ROWS=7, R15_PICK_PITCH=18, R15_PICK_HEADER=31, R15_PICK_PAD=9,
       R15_PICK_GUTTER=21, R15_PICK_TIP=9, R15_PICK_NOTE_H=R15_PICK_PITCH };
typedef struct {
 r15_rect card;
 r15_list_geo list;
 int side, tip_y; /* pointer on the left (-1) or right (+1) */
 int count, checked, focus, first;
 int pressed, start_y, start_first;
 bool dragging;
} r15_picker;

typedef enum { R15_PICK_STAY, R15_PICK_CANCEL, R15_PICK_CHOOSE } r15_pick_result;
void r15_pick_open(r15_picker *,int x,int y,int radius,int count,int checked);
int r15_pick_index(const r15_picker *,int row);
void r15_pick_move(r15_picker *,int delta);
r15_pick_result r15_pick_down(r15_picker *,int x,int y);
void r15_pick_drag(r15_picker *,int x,int y);
r15_pick_result r15_pick_up(r15_picker *);

/* Caller paints the frame first, then restores the selected anchor above the veil. */
typedef struct {
 uint32_t ink,paper,rule;
 void (*line)(int,int,int,int,uint32_t,int);
 void (*rect)(int,int,int,int,uint32_t);
 void (*mark)(int,int,int,int,int);
 void (*ring)(int,int,int,uint32_t,int);
 void (*word)(int x,int y,int width,const char *,uint32_t,bool center);
 bool hand_drawn;
} r15_pick_pen;
typedef struct { const char *label; bool hold; } r15_pick_row;
void r15_pick_draw(const r15_picker *,const r15_pick_pen *,const char *glyph,const char *current,
                   const r15_pick_row rows[],const char *footer);
