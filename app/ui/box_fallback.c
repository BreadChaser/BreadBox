#include "box_fallback.h"
#include "cold_code.h"

BB_MENU_OBJECT;

BB_MENU_CODE box_front_style box_front_choose(box_front_style style, bool has_cover, bool selected)
{
	return has_cover || !selected ? BOX_FRONT_NONE : style;
}

#ifdef BB_USE_RESIDENT_MODULE
#include "resident_module.h"

box_front_strap *box_front_strap_extract(box_front_style style, const uint32_t *pixels, int w, int h)
{
	const bb_resident_exports *e = bb_resident_exports_get();
	return e ? e->box_strap_extract(style, pixels, w, h) : NULL;
}

bool box_front_paint_strap(box_front_style style, const char *title, const unsigned char *font,
                          unsigned font_bytes, uint32_t *pixels, const box_front_strap *strap)
{
	const bb_resident_exports *e = bb_resident_exports_get();
	return e && e->box_front_paint(style, title, font, font_bytes, pixels, strap);
}
#else
#include "../../modules/resident/box_fallback.c"
#endif
