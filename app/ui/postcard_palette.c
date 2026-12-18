#include "postcard_palette.h"
#include "theme.h"
#include "ui_style.h"
#include "cold_code.h"
#include "theme_pack.h"

// A colour moved by what the shared theme pack did between the Day room and this one (channel by channel),
// so the board darkens in Night as the pages round it do. Day itself is unchanged.
PSX3D_COLD static uint32_t pc_follow(uint32_t c, uint32_t now, uint32_t day)
{
	uint32_t out = c & ~(uint32_t)UI_PC_RGB_MASK;
	for (unsigned sh = 0; sh < UI_PC_RGB_BITS; sh += UI_PC_CHANNEL_BITS) {
		uint32_t ref = (day >> sh) & UI_PC_CHANNEL_MAX, v = (c >> sh) & UI_PC_CHANNEL_MAX;
		if (ref)
			v = v * ((now >> sh) & UI_PC_CHANNEL_MAX) / ref;
		out |= (v > UI_PC_CHANNEL_MAX ? UI_PC_CHANNEL_MAX : v) << sh;
	}
	return out;
}

// Room themes: paper, cork and pins of the room; other themes: their own roles.
PSX3D_COLD void pc_palette_get(pc_palette *p)
{
	const theme_t *th = theme();
	const theme_room_t *r = theme_room(th);
	if (r && r->cork) {
		*p = (pc_palette){ r->paper, r->paper_edge, r->wax, r->ink, r->ink_soft, r->pin[2], theme_alpha(r->stamp, 255),
			r->cork, r->wood, r->wall, r->skirting, r->postmark, r->paper, theme_alpha(r->light, UI_PC_GLOW_ALPHA), th->shadow,
			{ r->pin[0], r->pin[1], r->pin[2], r->pin[3] }, r->paper_edge };
		if(th->look!=BB_LOOK_ROOM) { p->empty=th->text_muted; p->light=th->text_bright; p->glow=th->select_top; }
		else {   // the Room's Night: cork, cards and wall follow the pack's own Day-to-Night change
			const bb_theme_pack *now = theme_pack_active(), *day = theme_pack_get(BB_THEME_BASE_ROOM_DAY);
			if (now && day) {
				p->cork = pc_follow(p->cork, now->colors.cork_bg, day->colors.cork_bg);
				p->paper = pc_follow(p->paper, now->colors.surface, day->colors.surface);
				p->edge = pc_follow(p->edge, now->colors.surface, day->colors.surface);
				p->wall = pc_follow(p->wall, now->colors.top_bg, day->colors.top_bg);
				p->wall_low = pc_follow(p->wall_low, now->colors.top_bg, day->colors.top_bg);
			}
		}
		return;
	}
	*p = (pc_palette){ th->card_top, th->card_bottom, th->light, th->heading, th->text_muted, th->accent[2], th->danger,
		th->surface, th->section_line, th->help_bg, th->surface, th->value, th->text_bright, th->select_glow, th->shadow,
		{ th->accent[0], th->accent[1], th->accent[2], th->accent[3] }, th->text_muted };
}

