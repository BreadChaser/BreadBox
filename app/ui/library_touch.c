/* Shared catalog touch geometry; the room and list controllers use the same targets. */
#include <math.h>
#include "shelf.h"
#include "ui_style.h"
#include "cold_code.h"
#include "ui_card_slide.h"
#define X0 40.0f
PSX3D_COLD float bb_library_strip_length(const shelf_row *r) { return fmaxf(r->end - X0, 400); }
PSX3D_COLD float shelf_scene_strip_position(const shelf_row *r, float x) { return UI_ROOM_SKETCH_X + (x - X0) / bb_library_strip_length(r) * UI_ROOM_SKETCH_W; }
PSX3D_COLD int shelf_scene_strip_hit(const shelf_view *v, float x, float y)
{
	if (v->level != SHELF_ONE || y >= BAR_TOP) return -1;
	ui_room_card_unturn(&x,&y);
	if(y<UI_ROOM_SHELF_STRIP_Y || y>=UI_ROOM_SHELF_STRIP_Y+UI_ROOM_SHELF_STRIP_H)return -1;
	if(x<UI_ROOM_SKETCH_X-UI_ROOM_SKETCH_SLACK || x>=UI_ROOM_SKETCH_X+UI_ROOM_SKETCH_W+UI_ROOM_SKETCH_SLACK)return -1;
	const shelf_row *r = &v->rows[v->row];
	int best = -1;
	float bd = 1e9f;
	for (int i = 0; i < r->n; i++) {
		float d = fabsf(shelf_scene_strip_position(r, r->box[i].x) - x);
		if (d < bd) { bd = d; best = i; }
	}
	return best;
}
PSX3D_COLD int shelf_scene_card_hit(const shelf_view *v, float x, float y)
{
 if(y>=BAR_TOP)return -1;
 ui_room_card_unturn(&x,&y);
 if(x<UI_CARD_X || x>=UI_CARD_X+UI_CARD_W)return -1;
 const int row=(int)floorf(shelf_scene_category_scroll()+(y-UI_ROOM_CARD_ROWS_Y)/UI_CARD_ROW);
 return row>=0 && row<v->nrows?row:-1;
}

PSX3D_COLD int shelf_room_letter_hit(const shelf_view *v, float x, float y)
{
	ui_room_card_unturn(&x,&y);
	return shelf_card_letter_hit(v,x,y);
}
