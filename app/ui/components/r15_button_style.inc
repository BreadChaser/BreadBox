#pragma once
/* Ruled and Blue grid paper both keep clean buttons and the rail see-through over their lines. */
static inline bool r15_paper_has_lines(const bb_theme_pack *pack)
{
	return pack->bottom.paper_style == BB_THEME_PAPER_RULED ||
	       pack->bottom.paper_style == BB_THEME_PAPER_GRID;
}

/* Effective bottom-screen button style: the player's Customize > Button style
 * (0 Hand-drawn, 1 Clean) wins over the theme pack's own style (-1 Theme).
 * Shared by r15_chrome.inc and r15_screens.inc. */

static inline bb_theme_button_style r15_effective_button_style(const bb_theme_pack *pack)
{
	int pref = r15_button_style_pref();
	if (pref == R15_BTN_PREF_HAND) return BB_THEME_BTN_SKETCH;
	if (pref == R15_BTN_PREF_CLEAN) return BB_THEME_BTN_CLEAN;
	return pack->bottom.button_style;
}

/* One look for a controller button in text: under the Hand-drawn style it is the plain letter in
 * the theme's font, never a circled glyph. The 3DS font's circled buttons (U+E000..E005: A B X Y L R, three bytes
 * each) in a line of text become that letter; other styles keep the system glyphs. Two buffers: a row's value and
 * label are fitted one after the other. */
static inline const char *r15_plain_keys(const bb_theme_pack *pack, const char *s)
{
	static char buf[2][96];
	static int which;
	if (!s || !pack || r15_effective_button_style(pack) != BB_THEME_BTN_SKETCH || !strstr(s, "\xee\x80")) return s;
	static const char letters[] = "ABXYLR";
	char *out = buf[which ^= 1];
	unsigned n = 0;
	while (*s && n + 1 < sizeof(buf[0])) {
		unsigned char c1 = (unsigned char)s[1], c2 = c1 ? (unsigned char)s[2] : 0;
		if ((unsigned char)s[0] == 0xee && c1 == 0x80 && c2 >= 0x80 && c2 <= 0x85) {
			out[n++] = letters[c2 - 0x80];
			s += 3;
		} else {
			out[n++] = *s++;
		}
	}
	out[n] = '\0';
	return out;
}
