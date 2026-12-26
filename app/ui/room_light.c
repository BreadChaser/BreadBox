// The Room's light textures: ownership and the lightmapped draw's state (room_light.h). No SDK: room_scene.c gives
// the GPU side, tests/room/light.c a counting fake with a failure at every allocation in turn.
#include <string.h>
#include "room_light.h"
#include "cold_code.h"

BB_MENU_OBJECT;

static const unsigned char idle_texels[8 * 8 * 3] = { 0 };   // black: no draw samples it (the one-stage combiner)

const room_light_attr room_light_attrs[ROOM_LIGHT_ATTRS] BB_MENU_CONST = { { 2, 4 }, { 2, 2 }, { 1, 4 }, { 2, 2 } };
const room_light_stream room_light_streams[ROOM_LIGHT_STREAMS] BB_MENU_CONST = { { 16, 3, 0xC10 }, { 4, 1, 0x2 }, { 4, 1, 0x3 } };

bool room_light_load(room_light *l, const room_light_ops *o, const room_file *f, const void *file, int style)
{
	const int16_t *src = room_luv(f);
	if (!src || style < 0 || style >= ROOM_LIGHT_STYLES || (unsigned)style >= f->nstyle) return false;
	room_light_release(l, o);   // a second load never drops the first one's memory
	if (!l->idle) {
		if (!o->tex_make(ROOM_LIGHT_IDLE, idle_texels, 8, 8, sizeof(idle_texels))) return false;
		l->idle = true;
	}
	size_t bytes = (size_t)f->head->nvert * 4;
	if (!(l->uv = o->alloc(bytes))) return false;
	memcpy(l->uv, src, bytes);
	const room_bbr_tex *t = &f->tex[f->style[style].light];
	if (!o->tex_make(style, (const unsigned char *)file + t->offset, t->w, t->h, t->size)) {
		room_light_release(l, o);
		return false;
	}
	l->made[style] = true;
	o->uv_ready(l->uv, bytes, style);
	return true;
}

bool room_light_switch(room_light *l, const room_light_ops *o, const room_file *f, const void *file, int style)
{
	if (!l->uv || !l->idle || style < 0 || style >= ROOM_LIGHT_STYLES || (unsigned)style >= f->nstyle) return false;
	if (l->made[style]) return true;
	const room_bbr_tex *t = &f->tex[f->style[style].light];
	if (!o->tex_make(style, (const unsigned char *)file + t->offset, t->w, t->h, t->size))
		return false;
	l->made[style] = true;
	o->uv_ready(l->uv, (size_t)f->head->nvert * 4, style);
	o->bind(ROOM_LIGHT_IDLE);
	for (int i = 0; i < ROOM_LIGHT_STYLES; i++)
		if (i != style && l->made[i]) { o->tex_delete(i); l->made[i] = false; }
	return true;
}

void room_light_release(room_light *l, const room_light_ops *o)
{
	if (l->idle) o->bind(ROOM_LIGHT_IDLE);   // unit 1 off a lightmap before it is freed
	for (int i = 0; i < ROOM_LIGHT_STYLES; i++)
		if (l->made[i]) { o->tex_delete(i); l->made[i] = false; }
	if (l->uv) { o->release(l->uv); l->uv = NULL; }
}

void room_light_exit(room_light *l, const room_light_ops *o)
{
	room_light_release(l, o);
	if (l->idle) { o->tex_delete(ROOM_LIGHT_IDLE); l->idle = false; }
}

void room_light_draw(const room_light *l, const room_light_ops *o, int style)
{
	if (style < 0 || style >= ROOM_LIGHT_STYLES || !l->made[style] || !l->uv || !l->idle) return;
	o->stage(true);
	o->bind(style);
	o->layout(style);
	o->draw();
	o->layout(-1);
	o->bind(ROOM_LIGHT_IDLE);
	o->stage(false);
}
