#pragma once
#include "control_view.h"
#include "r15_picker.h"

typedef struct { int16_t x,y,w,h; } cd_rect;
typedef struct {
 cv_button_t id;
 cd_rect hit;
 int16_t x,y,r; /* cap centre, half width */
} cd_target_t;
typedef struct { const cd_target_t *t; unsigned n; } cd_layout_t;
const cd_layout_t *cd_layout(bool new_model);
const cd_layout_t *cd_slate_layout(void);
cd_rect cd_hotkey_row(unsigned i);

typedef enum { CD_REST, CD_PICKED, CD_HOTKEYS } cd_mode;
typedef enum { CD_IN_NONE, CD_IN_UP, CD_IN_DOWN, CD_IN_LEFT, CD_IN_RIGHT, CD_IN_A, CD_IN_B, CD_IN_X, CD_IN_Y,
 CD_IN_HOTKEYS, CD_IN_TAP, CD_IN_DRAG, CD_IN_RELEASE } cd_input_kind;
typedef struct { cd_input_kind kind; int x,y; } cd_input;
typedef enum { CD_OUT_NONE, CD_OUT_REDRAW, CD_OUT_CLOSE, CD_OUT_REFUSED, CD_OUT_ASK_RESET } cd_out;

typedef struct {
 control_view_t view;
 const cd_layout_t *layout;
 cd_layout_t active;
 cd_target_t targets[CV_SHOWN_COUNT];
 cd_mode mode;
 unsigned focus,sel;
 bool neutral,turbo;
 int dx;
 cv_button_t picked;
 r15_picker picker;
 const char *notice;
} cd_model;

/* The footer is part of the popup, independent of the scrolling rows. */
static inline cd_rect cd_turbo_box(const r15_picker *p)
{
 return (cd_rect){p->card.x+5,p->card.y+p->card.h-R15_PICK_NOTE_H-30,96,28};
}
static inline int cd_pick_id(const cd_model *m,int id)
{
 return m->turbo && cv_can_turbo(m->picked,id)?CV_TURBO+id:id;
}

void cd_open(cd_model *,const control_view_t *);
bool cd_top_edge(const cd_model *);
cd_out cd_step(cd_model *,const cd_input *);
bool cd_reset(cd_model *);
