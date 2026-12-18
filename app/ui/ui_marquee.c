// A line of text that scrolls inside its box when it does not fit (ui_marquee.h). Measuring happens only in
// ui_marquee_set, on a change; the offset is a pure function of the time.
#include <math.h>
#include <string.h>
#include <stdio.h>
#include "ui_marquee.h"
#include "cold_code.h"

PSX3D_COLD bool ui_marquee_set(ui_marquee_t *m, const char *key, C2D_Font font, const char *text, float size, float min,
                               float box_w, float now)
{
	char want[UI_MARQUEE_KEY];
	snprintf(want, sizeof(want), "%.220s\x1f%.150s", key ? key : "", text ? text : "");
	if (m->font == font && m->box_w == box_w && !strcmp(m->key, want)) return false;
	snprintf(m->key, sizeof(m->key), "%s", want);
	m->font = font;
	m->box_w = box_w;
	m->t0 = now;
	// one measure: widths grow with the size, so the largest size that fits follows from it
	const float w = text && *text ? ui_text_width(font, size, text) : 0;
	m->size = size;
	m->text_w = w;
	if (w > box_w) {
		const float fit = size * box_w / w;
		m->size = fit >= min ? fit : min;
		m->text_w = w * m->size / size;
	}
	return true;
}

PSX3D_COLD float ui_marquee_cycle(const ui_marquee_t *m)
{
	const float travel = m->text_w - m->box_w;
	return travel > 0 ? UI_MARQUEE_HOLD_START + travel / UI_MARQUEE_SPEED + UI_MARQUEE_HOLD_END : 0;
}

PSX3D_COLD float ui_marquee_offset(const ui_marquee_t *m, float now)
{
	const float travel = m->text_w - m->box_w, cycle = ui_marquee_cycle(m);
	if (cycle <= 0 || now <= m->t0) return 0;
	const float t = fmodf(now - m->t0, cycle);
	if (t < UI_MARQUEE_HOLD_START) return 0;
	const float glide = (t - UI_MARQUEE_HOLD_START) * UI_MARQUEE_SPEED;
	return glide < travel ? glide : travel;
}
