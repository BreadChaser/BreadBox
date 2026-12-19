/* The shelf's box rules that need no screen (shelf_frame.h).
 * Compiled into boot-loaded resident.bbm on 3DS and included directly by app/ui/shelf_frame.c on host. */
#include <stdbool.h>
#include "shelf_frame.h"
#ifdef BB_RESIDENT_MODULE_BUILD
#ifdef __arm__
#include "mod_libc.h"
#else
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#endif
#define SF_PUB(fn) mod_##fn
#else
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#define SF_PUB(fn) fn
#endif

/* ---- the name a box prints ---------------------------------------------------------------------------------
 * A library name is a file name, and dump sets hang tags on it: "Tetris (World) (Rev 1)", "Game (USA) [!]".
 * Only what is recognised as such a tag is taken off, from the end; every other bracket is part of the name
 * ("Donkey Kong (1994)", "Yu-Gi-Oh! (Duel Monsters) - Sacred Cards"). */
static bool word_is(const char *s, size_t n, const char *word) { return strlen(word) == n && !strncasecmp(s, word, n); }
static bool starts(const char *s, size_t n, const char *word) { size_t m = strlen(word); return n >= m && !strncasecmp(s, word, m); }
// one comma-separated part of a round-bracket group: a region, a language code
static bool tag_part(const char *s, size_t n)
{
	static const char *const regions[] = { "USA", "Europe", "Japan", "World", "Asia", "Australia", "Brazil", "Canada", "China",
		"France", "Germany", "Italy", "Korea", "Netherlands", "Spain", "Sweden", "UK", "Russia", "Taiwan", "Hong Kong",
		"Scandinavia", "Latin America", "Mexico", "Portugal", "Greece", "Denmark", "Norway", "Finland", "Poland",
		"U", "E", "J", "UE", "JU", "JUE", "W", "PAL", "NTSC", "NTSC-U", "NTSC-J" };
	for (unsigned i = 0; i < sizeof(regions) / sizeof(regions[0]); i++) if (word_is(s, n, regions[i])) return true;
	// a language code as the sets write it: "En", "Ja", "Pt-BR", "Zh-Hans"
	static const char codes[] = "EnJaFrDeEsItNlPtSvNoDaFiZhKoPlRuElTrArHeHuCsCa";
	// alone, or with a country or script as the sets write them ("Pt-BR", "Zh-Hans"); "He-Man" is a name
	bool plain = n == 2, country = n == 5 && s[2] == '-' && s[3] >= 'A' && s[3] <= 'Z' && s[4] >= 'A' && s[4] <= 'Z';
	bool script = n == 7 && s[2] == '-' && (!strncmp(s + 3, "Hans", 4) || !strncmp(s + 3, "Hant", 4));
	if (plain || country || script)
		for (const char *c = codes; *c; c += 2) if (s[0] == c[0] && s[1] == c[1]) return true;
	return false;
}
// the inside of one bracket group: is all of it a dump tag?
static bool tag_group(const char *s, size_t n, bool square)
{
	if (!n) return false;
	if (square) {   // "[!]", "[b1]", "[h2C]", "[T+Eng1.0]", "[SLUS-00594]": no real name ends in one word in square brackets
		if (starts(s, n, "T+") || starts(s, n, "T-")) return true;
		return !memchr(s, ' ', n);
	}
	static const char *const whole[] = { "SGB Enhanced", "GB Compatible", "Rumble Version", "Unl", "Pirate", "Demo", "Sample",
		"Kiosk", "Promo", "Debug", "Aftermarket", "Homebrew", "Hack", "Virtual Console", "Wii Virtual Console",
		"Switch Online", "GameCube", "NP", "Not for Resale", "Long Box", "Longbox", "Translated",
		"CGB+SGB Enhanced", "GBA Enhanced" };
	for (unsigned i = 0; i < sizeof(whole) / sizeof(whole[0]); i++) if (word_is(s, n, whole[i])) return true;
	// a word and its number: "Rev 1", "Rev A", "Beta 2", "Proto", "Alt 1", "Disc 2", "v1.1"
	static const char *const numbered[] = { "Rev", "Beta", "Proto", "Alt", "Disc", "Disk", "Possible Proto" };
	for (unsigned i = 0; i < sizeof(numbered) / sizeof(numbered[0]); i++) {
		size_t m = strlen(numbered[i]);
		if (!starts(s, n, numbered[i]) || (n > m && s[m] != ' ')) continue;
		if (n == m) return true;
		// what follows is a number ("2", "1.1") or one letter ("A"); "Disk Drive" is a name
		const char *rest = s + m + 1;
		size_t k = n - m - 1, digits = 0;
		for (size_t j = 0; j < k; j++) digits += (rest[j] >= '0' && rest[j] <= '9') || (rest[j] == '.' && j);
		if (k && k <= 5 && (digits == k || (k == 1 && ((rest[0] | 32) >= 'a' && (rest[0] | 32) <= 'z')))) return true;
	}
	if ((s[0] == 'v' || s[0] == 'V') && n >= 2 && n <= 8 && s[1] >= '0' && s[1] <= '9') return true;
	// a list of regions or languages: "USA, Europe", "En,Fr,De,Es,It"
	for (size_t i = 0; i < n; ) {
		size_t e = i;
		while (e < n && s[e] != ',' && s[e] != '+') e++;
		if (!tag_part(s + i, e - i)) return false;
		i = e + 1;
		while (i < n && s[i] == ' ') i++;
		if (e < n && i >= n) return false;   // ends in a comma
	}
	return true;
}

void SF_PUB(shelf_frame_title)(char *title, size_t cap, const char *const *types)
{
	char clean[512];
	size_t n = strlen(title);
	if (!cap || n >= sizeof(clean) - 8) return;
	memcpy(clean, title, n + 1);
	// the file's type, when it is one of the system's own (".gb"; never the "." of "Bros." or "Vol.2")
	char *dot = strrchr(clean, '.');
	for (int i = 0; dot && types && types[i]; i++) if (!strcasecmp(dot, types[i])) { *dot = 0; n = (size_t)(dot - clean); break; }
	for (char *p = clean; *p; p++) if (*p == '_' || *p == '\t') *p = ' ';
	// tags, from the end, as long as the last bracket group is one
	for (;;) {
		while (n && clean[n - 1] == ' ') clean[--n] = 0;
		if (!n || (clean[n - 1] != ')' && clean[n - 1] != ']')) break;
		char open = clean[n - 1] == ')' ? '(' : '[';
		char *from = NULL;
		for (size_t i = n; i-- > 0; ) if (clean[i] == open) { from = clean + i; break; }   // none: an unmatched bracket stays
		if (!from || !tag_group(from + 1, (size_t)(clean + n - 1 - (from + 1)), open == '[')) break;
		*from = 0;
		n = (size_t)(from - clean);
	}
	// "Legend of Zelda, The - Link's Awakening" -> "The Legend of Zelda - Link's Awakening"
	char *the = strstr(clean, ", The");
	if (the && (!the[5] || the[5] == ' ')) {
		size_t head = (size_t)(the - clean);
		memmove(clean + 4, clean, head);                      // room: ", The" is five bytes, "The " four
		memcpy(clean, "The ", 4);
		memmove(clean + 4 + head, the + 5, strlen(the + 5) + 1);
	}
	if (!strncmp(clean, "Pokemon", 7)) {                        // as the boxes print it
		memmove(clean + 8, clean + 7, strlen(clean + 7) + 1);
		memcpy(clean, "Pok\xc3\xa9mon", 8);
	}
	char *first = clean;
	while (*first == ' ') first++;
	for (char *p = first; *p; p++) while (p[0] == ' ' && p[1] == ' ') memmove(p, p + 1, strlen(p));
	n = strlen(first);
	while (n && first[n - 1] == ' ') first[--n] = 0;
	if (!n) return;   // nothing but tags: the name stays as the library has it
	if (n >= cap) {   // whole UTF-8 characters only
		n = cap - 1;
		while (n && ((unsigned char)first[n] & 0xc0) == 0x80) n--;
	}
	memmove(title, first, n);
	title[n] = 0;
}

float SF_PUB(shelf_frame_scale)(const float box_thw[3], const float clip_thw[3])
{
	float k = 1;
	for (int i = 1; i < 3; i++)
		if (clip_thw[i] > 0 && box_thw[i] / clip_thw[i] > k) k = box_thw[i] / clip_thw[i];
	return k;
}

void SF_PUB(shelf_frame_rig)(float cam[6], const float pivot[3], float k)
{
	for (int i = 0; i < 6; i++) cam[i] = pivot[i % 3] + (cam[i] - pivot[i % 3]) * k;
}

void SF_PUB(shelf_frame_cover)(float rect[4], float picture_w, float picture_h, float front_w, float front_h)
{
	if (picture_w <= 0 || picture_h <= 0 || front_w <= 0 || front_h <= 0) return;
	float picture = picture_w / picture_h, front = front_w / front_h;
	if (picture > front) {          // a wider picture: its sides are left off
		float cut = (rect[2] - rect[0]) * (1 - front / picture) / 2;
		rect[0] += cut; rect[2] -= cut;
	} else if (picture < front) {   // a taller picture: its top and bottom
		float cut = (rect[3] - rect[1]) * (1 - picture / front) / 2;
		rect[1] += cut; rect[3] -= cut;
	}
}

int SF_PUB(shelf_frame_title_break)(const char *title);
const char *SF_PUB(shelf_frame_title_second)(const char *title, int at);
int SF_PUB(shelf_frame_title_lines)(const char *title, float width, float px, float along, float across, float two_px);

int SF_PUB(shelf_frame_title_set)(const char *title, float mid, float y0, float len, float across, float most,
                          shelf_frame_measure measure, void *ctx, shelf_frame_set *out)
{
	memset(out, 0, sizeof(*out));
	if (!title || !*title || strlen(title) >= sizeof(out->line[0].text)) return 0;
	float px = fminf(fmaxf(across - 8, 8), most), least = fminf(px, 10);
	// two lines share the spine: each as tall as half of it allows
	float two = fminf(fmaxf((across - 4) / 2 - 2, least), most > 15 ? 15 : 13);
	out->lines = SF_PUB(shelf_frame_title_lines)(title, measure(ctx, title, px), px, len, across, two);
	if (out->lines < 2) strcpy(out->line[0].text, title);
	else {
		int at = SF_PUB(shelf_frame_title_break)(title);
		memcpy(out->line[0].text, title, (size_t)at);
		strcpy(out->line[1].text, SF_PUB(shelf_frame_title_second)(title, at));
	}
	float pitch = (two + 2) / 2;   // the first line nearer the front cover
	for (int i = 0; i < out->lines; i++) {
		shelf_frame_line *l = &out->line[i];
		l->px = out->lines < 2 ? px : two;
		l->squeeze = 1;
		l->across = out->lines < 2 ? 0 : i ? pitch : -pitch;
		float w = measure(ctx, l->text, l->px);
		if (w > len && w > 0) {   // smaller down to the least size, then squeezed along the spine: never cut
			float fit = fmaxf(l->px * len / w, fminf(l->px, least));
			w *= fit / l->px;
			l->px = fit;
			if (w > len) { l->squeeze = len / w; w = len; }
		}
		l->width = w;
		l->start = fminf(fmaxf(mid - w / 2, y0), y0 + len - w);
	}
	return out->lines;
}

// whole characters in a UTF-8 text
static int letters_in(const char *s)
{
	int n = 0;
	for (; *s; s++) n += ((unsigned char)*s & 0xc0) != 0x80;
	return n;
}
// The first n bytes of text as one jewel line at px: narrowed, then smaller down to least, then narrowed as it needs.
// Returns whether it fits without narrowing past `narrow`.
static bool jewel_line(shelf_frame_line *l, const char *text, size_t n, float len, float px, float least, float narrow, float track,
                       shelf_frame_measure measure, void *ctx)
{
	memcpy(l->text, text, n);
	l->text[n] = 0;
	float gaps = track * (float)(letters_in(l->text) - 1), room = fmaxf(len - gaps, 1);
	float w = measure(ctx, l->text, px);   // the letters alone, at px
	l->px = px;
	l->squeeze = 1;
	if (w > room && w > 0) {
		float k = room / w;   // what the letters must shrink by
		if (k < narrow) {
			l->px = fmaxf(px * k / narrow, fminf(px, least));
			w *= l->px / px;
		}
		l->squeeze = fminf(1, room / w);
	}
	l->across = 0;
	l->width = w * l->squeeze + gaps;
	return l->squeeze >= narrow - .001f;
}

int SF_PUB(shelf_frame_jewel_title_set)(const char *title, float mid, float y0, float len, float across, float most, float least,
                                float narrow, float track, shelf_frame_measure measure, void *ctx, shelf_frame_set *out)
{
	memset(out, 0, sizeof(*out));
	if (!title || !*title || strlen(title) >= sizeof(out->line[0].text)) return 0;
	float px = fmaxf(fminf(most, across - 2), 1);
	narrow = fminf(fmaxf(narrow, .05f), 1);
	shelf_frame_line *l = &out->line[0];
	if (!jewel_line(l, title, strlen(title), len, px, least, narrow, track, measure, ctx)) {
		const char *dash = strstr(title, " - ");
		if (dash && dash > title) jewel_line(l, title, (size_t)(dash - title), len, px, least, narrow, track, measure, ctx);
	}
	l->start = fminf(fmaxf(mid - l->width / 2, y0), y0 + len - l->width);
	return out->lines = 1;
}

// The first n bytes of text at the largest of `sizes` that fits len; -1 when none does.
static int step_fit(shelf_frame_line *l, const char *text, size_t n, float len, int sizes, shelf_frame_step_measure measure, void *ctx)
{
	memcpy(l->text, text, n);
	l->text[n] = 0;
	for (int s = 0; s < sizes; s++) {
		float w = measure(ctx, l->text, s);
		if (w <= len) {
			l->px = (float)s;
			l->squeeze = 1;
			l->width = w;
			return s;
		}
	}
	return -1;
}

int SF_PUB(shelf_frame_jewel_steps_set)(const char *title, float mid, float y0, float len, int sizes,
                                shelf_frame_step_measure measure, void *ctx, shelf_frame_set *out)
{
	memset(out, 0, sizeof(*out));
	if (!title || !*title || strlen(title) >= sizeof(out->line[0].text) || sizes < 1) return 0;
	shelf_frame_line *l = &out->line[0];
	const char *dash = strstr(title, " - ");
	size_t n = strlen(title), name = dash && dash > title ? (size_t)(dash - title) : n;
	if (step_fit(l, title, n, len, sizes, measure, ctx) < 0 && (name == n || step_fit(l, title, name, len, sizes, measure, ctx) < 0)) {
		memcpy(l->text, title, name);   // the shorter, smallest, narrowed
		l->text[name] = 0;
		float w = measure(ctx, l->text, sizes - 1);
		l->px = (float)(sizes - 1);
		l->squeeze = w > len && w > 0 ? len / w : 1;
		l->width = w * l->squeeze;
	}
	l->across = 0;
	l->start = fminf(fmaxf(mid - l->width / 2, y0), y0 + len - l->width);
	return out->lines = 1;
}

int SF_PUB(shelf_frame_cells)(int boxes, float thinnest, float cubby, int most)
{
	int need = boxes < most ? boxes : most;
	if (thinnest > 0 && cubby > 0) {
		int fit = (int)(cubby / (thinnest + .5f)) + 4;
		if (fit < need) need = fit;
	}
	return need < 1 ? 1 : need;
}

int SF_PUB(shelf_frame_title_break)(const char *title)
{
	int n = (int)strlen(title), best = -1;
	for (int i = 1; i < n - 1; i++)
		if (title[i] == ' ' && (best < 0 || abs(2 * i - n) < abs(2 * best - n))) best = i;
	// "Name - Subtitle": break before the dash when it is about as central (within a sixth of the title)
	const char *dash = strstr(title, " - ");
	if (dash && best >= 0 && abs(2 * (int)(dash - title) - n) <= abs(2 * best - n) + n / 3) best = (int)(dash - title);
	return best;
}

const char *SF_PUB(shelf_frame_title_second)(const char *title, int at)
{
	const char *s = title + at + 1;
	if (s[0] == '-' && s[1] == ' ' && s[2]) s += 2;
	return s;
}

int SF_PUB(shelf_frame_title_lines)(const char *title, float width, float px, float along, float across, float two_px)
{
	if (width <= along || width <= 0) return 1;
	if (across < 2 * (two_px + 2) + 4) return 1;   // two lines, a pixel of air round each, the folded edges
	int at = SF_PUB(shelf_frame_title_break)(title), n = (int)strlen(title);
	if (at < 0) return 1;
	// the letters each setting ends with: one line made smaller to fit, or two lines, the longer one fitted
	float one = px * along / width, longer = width * (at > n - at - 1 ? at : n - at - 1) / n * two_px / px;
	float two = longer > along ? two_px * along / longer : two_px;
	return two > one * 1.15f ? 2 : 1;
}
