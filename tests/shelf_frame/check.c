// Host checks of the shelf's box rules (app/ui/shelf_frame.c) over the whole package table
// (include/breadbox/bb_packages.h), with the shipped room and hands files: every box of every
// system stands whole in the frame on its shelf at every camera position along it, and in the
// hands through every clip; a cover is never stretched; a spine title is never cut.
#include "bb_packages.h"
#include "shelf_frame.h"
#include "room.h"
#include "hands.h"
#include "ui_style.h"
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define ROWS(name, n, init) static const bb_package name[n] = init;
BB_PACKAGE_TABLE(ROWS)
#define ENTRY(name, n, init) { #name, name, n },
static const struct { const char *name; const bb_package *rows; int n; } table[] = { BB_PACKAGE_TABLE(ENTRY) };
#define TABLES ((int)(sizeof(table) / sizeof(table[0])))

static void *slurp(const char *path, size_t *size)
{
	FILE *f = fopen(path, "rb");
	if (!f) return NULL;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	void *p = aligned_alloc(16, (size_t)(n + 15) & ~(size_t)15);
	if (p && fread(p, 1, (size_t)n, f) != (size_t)n) { free(p); p = NULL; }
	fclose(f);
	*size = (size_t)n;
	return p;
}

// screen position (400x240, y down) of a world point through the room's camera; false behind it
static bool project(const float m[16], const float q[3], float *sx, float *sy)
{
	float c[4];
	for (int r = 0; r < 4; r++) c[r] = m[r * 4] * q[0] + m[r * 4 + 1] * q[1] + m[r * 4 + 2] * q[2] + m[r * 4 + 3];
	if (c[3] <= 1) return false;
	*sx = 200 - 200 * c[1] / c[3];
	*sy = 120 - 120 * c[0] / c[3];
	return true;
}
typedef struct { float x0, y0, x1, y1; bool ok; } bounds;
static void grow(bounds *b, const float m[16], const float q[3])
{
	float x, y;
	if (!project(m, q, &x, &y)) { b->ok = false; return; }
	if (x < b->x0) b->x0 = x;
	if (x > b->x1) b->x1 = x;
	if (y < b->y0) b->y0 = y;
	if (y > b->y1) b->y1 = y;
}
static const bounds none = { 1e9f, 1e9f, -1e9f, -1e9f, true };

// ---- the table itself, and which row a game takes
static void check_table(void)
{
	for (int i = 0; i < TABLES; i++) {
		const bb_package *r = table[i].rows;
		for (int k = 0; k < table[i].n; k++) {
			CHECK(r[k].width > 20 && r[k].width < 300 && r[k].height > 20 && r[k].height < 300 && r[k].depth > 3 && r[k].depth < 80,
				"%s row %d: %.1f x %.1f x %.1f mm", table[i].name, k, r[k].width, r[k].height, r[k].depth);
			CHECK(r[k].style == r[0].style, "%s row %d: one system's boxes share a style", table[i].name, k);
			CHECK(r[k].width == r[0].width && r[k].height == r[0].height, "%s row %d: one system's boxes share a cover size", table[i].name, k);
		}
	}
	// the retail Game Boy carton prints no system name on its spine and has no band on its back
	CHECK(!pocket_carton[0].band_label, "no label on the Game Boy carton");
	// the Game Boy family shares one carton format (the retail boxes do)
	CHECK(pocket_carton[0].width == advance_carton[0].width && pocket_carton[0].height == advance_carton[0].height, "Game Boy and Advance cartons share a cover size");
	CHECK(fabsf(pocket_carton[0].depth - advance_carton[0].depth) <= 2, "and their thickness within 2 mm");
	// and stands as tall as a jewel case
	CHECK(pocket_carton[0].height == jewel_case[0].height, "a carton is as tall as a jewel case");
}

// ---- a cover on a box front
static void check_cover(void)
{
	static const float pic[][2] = { { 512, 512 }, { 512, 519 }, { 512, 458 }, { 300, 512 }, { 512, 256 }, { 1, 1 } };
	for (int i = 0; i < TABLES; i++)
		for (unsigned p = 0; p < sizeof(pic) / sizeof(pic[0]); p++) {
			const bb_package *r = table[i].rows;
			// the picture in the top left of a 512 texture, top = 1 (covers.c)
			float u = pic[p][0] / 512, v = 1 - pic[p][1] / 512, part[4] = { 0, 1, u, v };
			shelf_frame_cover(part, pic[p][0], pic[p][1], r->width, r->height);
			float w = (part[2] - part[0]) * 512, h = (part[1] - part[3]) * 512;
			CHECK(w > 0 && h > 0 && part[0] >= 0 && part[2] <= u + 1e-6f && part[1] <= 1 && part[3] >= v - 1e-6f, "%s: the part lies in the picture", table[i].name);
			CHECK(fabsf(w / h - r->width / r->height) < .002f, "%s, picture %g x %g: drawn %.3f, front %.3f", table[i].name, pic[p][0], pic[p][1], w / h, r->width / r->height);
			CHECK(fabsf(w - pic[p][0]) < .01f || fabsf(h - pic[p][1]) < .01f, "%s: one side of the picture is whole", table[i].name);
			CHECK(fabsf((part[0] + part[2]) - u) < 1e-5f && fabsf((part[1] + part[3]) - (1 + v)) < 1e-5f, "%s: centred", table[i].name);
		}
	float same[4] = { 0, 1, .5f, .5f };
	shelf_frame_cover(same, 256, 256, 125, 125);
	CHECK(same[0] == 0 && same[1] == 1 && same[2] == .5f && same[3] == .5f, "a picture of the front's proportions is whole");
	float bad[4] = { 0, 1, 1, 0 };
	shelf_frame_cover(bad, 0, 0, 125, 125);
	CHECK(bad[2] == 1 && bad[3] == 0, "no picture size: left alone");
}

// ---- a title down a spine
static void check_title(void)
{
	const char *zelda = "Legend of Zelda, The - Link's Awakening";
	int at = shelf_frame_title_break(zelda);
	CHECK(at > 0 && zelda[at] == ' ' && abs(2 * at - (int)strlen(zelda)) <= 6, "break near the middle (%d of %d)", at, (int)strlen(zelda));
	const char *clean = "The Legend of Zelda - Link's Awakening";
	at = shelf_frame_title_break(clean);
	CHECK(at == 19 && !strcmp(shelf_frame_title_second(clean, at), "Link's Awakening"), "a name and its subtitle break at the dash, which is not printed (%d)", at);
	CHECK(!strcmp(shelf_frame_title_second("Super Mario Land", 5), "Mario Land") && !strcmp(shelf_frame_title_second("A -", 1), "-"), "no dash: the line as it is");
	at = shelf_frame_title_break("Kid Icarus - Of Myths and Monsters");
	CHECK(!strcmp(shelf_frame_title_second("Kid Icarus - Of Myths and Monsters", at), "Of Myths and Monsters"), "Kid Icarus breaks at its dash (%d)", at);
	CHECK(shelf_frame_title_break("Tetris") < 0 && shelf_frame_title_break("") < 0 && shelf_frame_title_break(" a") < 0, "no space: no break");
	// a 38 px carton spine, 180 px along, 20 px letters, two lines of 15 px
	CHECK(shelf_frame_title_lines("Tetris", 60, 20, 180, 38, 15) == 1, "a short title: one line");
	CHECK(shelf_frame_title_lines("Bionic Commando", 185, 20, 180, 38, 15) == 1, "a little too long: one line, a little smaller");
	CHECK(shelf_frame_title_lines(zelda, 400, 20, 180, 38, 15) == 2, "one line would be 9 px, two are 15: two lines");
	CHECK(shelf_frame_title_lines("Supercalifragilisticexpialidocious", 400, 20, 180, 38, 15) == 1, "nothing to break at: one line");
	// a 17 px jewel case spine holds one line
	CHECK(shelf_frame_title_lines(zelda, 230, 8.8f, 150, 17, 8.8f) == 1, "a thin spine: one line");
	// the name a box prints: dump tags and the system's own file type off, everything else kept
	static const char *const types[] = { ".gb", ".gbc", ".cue", ".bin", NULL };
	static const char *const names[][2] = {
		{ "Balloon Kid (USA, Europe)", "Balloon Kid" },
		{ "Legend of Zelda, The - Link's Awakening (USA, Europe) (Rev 2)", "The Legend of Zelda - Link's Awakening" },
		{ "Game & Watch Gallery (USA) (Rev 1) (SGB Enhanced)", "Game & Watch Gallery" },
		{ "R-Type DX (USA, Europe) (GB Compatible)", "R-Type DX" },
		{ "Donkey Kong Country (USA, Europe) (En,Fr,De,Es,It)", "Donkey Kong Country" },
		{ "Tetris (World) (Rev 1).gb", "Tetris" }, { "Tetris", "Tetris" }, { "Crash Bandicoot", "Crash Bandicoot" },
		{ "Final Fantasy VII (USA) (Disc 2)", "Final Fantasy VII" }, { "Game (Japan) (v1.1) [!]", "Game" },
		{ "Game (USA) (Beta 2) [b1]", "Game" }, { "Game (Europe) (Proto)", "Game" }, { "Game (USA) (Unl)", "Game" },
		{ "Game [SLUS-00594]", "Game" }, { "Game_Name (U)", "Game Name" }, { "Pokemon - Crystal Version (USA, Europe) (Rev 1)", "Pok\xc3\xa9mon - Crystal Version" },
		{ "Simpsons, The (USA)", "The Simpsons" },
		// real words in brackets, real dots: part of the name
		{ "Donkey Kong (1994)", "Donkey Kong (1994)" }, { "Donkey Kong (1994) (World)", "Donkey Kong (1994)" },
		{ "Driver (You Are the Wheelman)", "Driver (You Are the Wheelman)" },
		{ "Metal Gear Solid (VR Missions) (USA)", "Metal Gear Solid (VR Missions)" },
		{ "Yu-Gi-Oh! (Duel Monsters) - Sacred Cards", "Yu-Gi-Oh! (Duel Monsters) - Sacred Cards" },
		{ "Yu-Gi-Oh! (Duel Monsters) - Sacred Cards (USA)", "Yu-Gi-Oh! (Duel Monsters) - Sacred Cards" },
		{ "Donkey Kong Jr.", "Donkey Kong Jr." }, { "WarioWare, Inc.", "WarioWare, Inc." }, { "Super Mario Bros.", "Super Mario Bros." },
		{ "Final Fantasy VII Vol.2", "Final Fantasy VII Vol.2" }, { "Mr. Driller (USA)", "Mr. Driller" },
		{ "Thexder (No Limits)", "Thexder (No Limits)" }, { "Game (Jr)", "Game (Jr)" }, { "Theme Park", "Theme Park" },
		{ "Masters of the Universe (He-Man)", "Masters of the Universe (He-Man)" }, { "Famicom (Disk Drive)", "Famicom (Disk Drive)" },
		{ "Game (Rev Edition)", "Game (Rev Edition)" }, { "Game (Beta Test)", "Game (Beta Test)" }, { "Game (Disc World)", "Game (Disc World)" },
		{ "Game (Pt-BR)", "Game" }, { "Game (Zh-Hans)", "Game" }, { "Game (Rev A)", "Game" }, { "Game (Rev 1.1)", "Game" }, { "Game (Disk 2)", "Game" },
		{ "Shantae (USA) (GBA Enhanced)", "Shantae" }, { "Game (USA) (CGB+SGB Enhanced)", "Game" },
		// brackets that do not pair up are left alone
		{ "Game)", "Game)" }, { ")", ")" }, { "Game]", "Game]" }, { "Game (USA", "Game (USA" }, { "Game USA)", "Game USA)" }, { "Game (USA))", "Game (USA))" },
		{ "Game.gba", "Game.gba" },   // not one of this system's types
		// nothing but tags: kept as the library has it, never empty
		{ "(USA)", "(USA)" }, { "(USA) (Rev 1)", "(USA) (Rev 1)" }, { "[!]", "[!]" }, { "   ", "   " }, { "", "" } };
	for (unsigned i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
		char t[BB_TITLE_LEN];
		snprintf(t, sizeof(t), "%s", names[i][0]);
		shelf_frame_title(t, sizeof(t), types);
		CHECK(!strcmp(t, names[i][1]), "\"%s\" prints as \"%s\", wanted \"%s\"", names[i][0], t, names[i][1]);
	}
	// a name as long as the library stores (95 bytes) stays whole, with and without a tag; UTF-8 stays whole
	char longest[BB_TITLE_LEN], t[BB_TITLE_LEN];
	memset(longest, 'W', sizeof(longest) - 1); longest[sizeof(longest) - 1] = 0;
	strcpy(t, longest); shelf_frame_title(t, sizeof(t), types);
	CHECK(!strcmp(t, longest), "a 95-byte name is kept whole");
	memcpy(longest + 89, " (USA)", 6);
	strcpy(t, longest); shelf_frame_title(t, sizeof(t), types);
	CHECK(strlen(t) == 89 && t[88] == 'W', "a 95-byte name loses only its tag (%d)", (int)strlen(t));
	strcpy(t, "\xe3\x82\xbc\xe3\x83\xab\xe3\x83\x80\xe3\x81\xae\xe4\xbc\x9d\xe8\xaa\xac (Japan)"); shelf_frame_title(t, sizeof(t), NULL);
	CHECK(!strcmp(t, "\xe3\x82\xbc\xe3\x83\xab\xe3\x83\x80\xe3\x81\xae\xe4\xbc\x9d\xe8\xaa\xac"), "a UTF-8 name keeps every byte");
	// a buffer too small for the name holds whole characters: never half of a multi-byte one
	strcpy(t, "Pokemon Red"); shelf_frame_title(t, 5, NULL);            // "Pok" + two-byte e: four bytes would cut it
	CHECK(!strcmp(t, "Pok"), "a two-byte letter is not cut in half (%d bytes)", (int)strlen(t));
	strcpy(t, "Pokemon Red"); shelf_frame_title(t, 6, NULL);
	CHECK(!strcmp(t, "Pok\xc3\xa9"), "and is whole when it fits (%d bytes)", (int)strlen(t));
	for (size_t cap = 2; cap <= 20; cap++) {                             // three-byte letters, every buffer size
		strcpy(t, "\xe3\x82\xbc\xe3\x83\xab\xe3\x83\x80\xe3\x81\xae\xe4\xbc\x9d\xe8\xaa\xac");
		shelf_frame_title(t, cap, NULL);
		size_t n = strlen(t), whole = (cap - 1) / 3 * 3;
		CHECK(n == (whole > 18 ? 18 : whole) && n % 3 == 0, "cap %d keeps %d bytes of three-byte letters", (int)cap, (int)n);
	}
	// every title breaks into two parts that together hold every letter
	static const char *const titles[] = { "Pokemon - Crystal Version", "Donkey Kong Country (USA, Europe) (En,Fr,De,Es,It)", "A B", "R-Type DX" };
	for (unsigned i = 0; i < sizeof(titles) / sizeof(titles[0]); i++) {
		int b = shelf_frame_title_break(titles[i]);
		CHECK(b > 0 && b < (int)strlen(titles[i]) - 1 && titles[i][b] == ' ', "%s: break at a space inside", titles[i]);
	}
}

// ---- a title set on a spine: every letter, inside the spine, for every length the library stores
static float letters(void *ctx, const char *text, float px)
{
	// widths like a proportional font's at 30 units a line: capitals and wide letters wide, a multi-byte character one letter
	float w = 0;
	int *calls = ctx;
	if (calls) (*calls)++;
	for (const unsigned char *c = (const unsigned char *)text; *c; c++) {
		if ((*c & 0xc0) == 0x80) continue;
		w += *c == 'W' || *c == 'M' || *c >= 0x80 ? .95f : *c == ' ' || *c == 'i' || *c == 'l' || *c == '.' ? .3f : *c >= 'A' && *c <= 'Z' ? .7f : .52f;
	}
	return w * px;
}
static void check_one(const char *title, float across, float most)
{
	shelf_frame_set set;
	const float y0 = 12, len = 180 * (across < 20 ? .77f : .9f), mid = y0 + len / 2;
	int lines = shelf_frame_title_set(title, mid, y0, len, across, most, letters, NULL, &set);
	CHECK(lines == 1 || lines == 2, "\"%s\" on %g px: %d lines", title, across, lines);
	if (lines < 1) return;
	// every letter, in order: the lines joined by the space (or the " - ") they were broken at
	char joined[2 * BB_TITLE_LEN + 4];
	snprintf(joined, sizeof(joined), "%s", set.line[0].text);
	if (lines == 2) {
		size_t n = strlen(joined);
		bool dash = !strncmp(title + n, " - ", 3) && !strcmp(title + n + 3, set.line[1].text);
		snprintf(joined + n, sizeof(joined) - n, "%s%s", dash ? " - " : " ", set.line[1].text);
	}
	CHECK(!strcmp(joined, title), "\"%s\" on %g px was set as \"%s\"", title, across, joined);
	CHECK(!strstr(set.line[0].text, "...") || strstr(title, "..."), "no ellipsis added");
	for (int i = 0; i < lines; i++) {
		const shelf_frame_line *l = &set.line[i];
		float drawn = letters(NULL, l->text, l->px) * l->squeeze;
		CHECK(l->px >= fminf(across - 8 < 8 ? 8 : across - 8, 8) - .01f && l->px <= most + .01f && l->squeeze > 0 && l->squeeze <= 1,
			"\"%s\" on %g px, line %d: %g px, squeeze %g", title, across, i, l->px, l->squeeze);
		CHECK(l->start >= y0 - .01f && l->start + drawn <= y0 + len + .5f, "\"%s\" on %g px, line %d: %g..%g of %g..%g",
			title, across, i, l->start, l->start + drawn, y0, y0 + len);
		CHECK(fabsf(drawn - l->width) < .5f, "the width as set is the width drawn");
		// across the spine: the line box inside the spine's face
		CHECK(fabsf(l->across) + l->px / 2 <= across / 2 + 1.5f, "\"%s\" on %g px, line %d: %g px letters %g off the middle", title, across, i, l->px, l->across);
		CHECK(l->text[0] != ' ' && l->text[strlen(l->text) - 1] != ' ' && ((unsigned char)l->text[0] & 0xc0) != 0x80, "whole words, whole characters");
	}
}
static void check_set(void)
{
	static const float spines[][2] = { { 17, 15 }, { 27, 15 }, { 37, 15 }, { 38, 20 }, { 40, 15 }, { 54, 15 } };
	static const char *const real[] = { "Tetris", "Donkey Kong (1994)", "Yu-Gi-Oh! (Duel Monsters) - Sacred Cards", "Donkey Kong Jr.",
		"WarioWare, Inc.", "Final Fantasy VII Vol.2", "The Legend of Zelda - Link's Awakening", "Kid Icarus - Of Myths and Monsters",
		"Street Fighter Alpha - Warriors' Dreams", "Supercalifragilisticexpialidocious", "A - B", "A B",
		"Pok\xc3\xa9mon - Crystal Version", "\xe3\x82\xbc\xe3\x83\xab\xe3\x83\x80\xe3\x81\xae\xe4\xbc\x9d\xe8\xaa\xac \xe5\xa4\xa2\xe3\x82\x92\xe3\x81\xbf\xe3\x82\x8b\xe5\xb3\xb6",
		"CODENAME - KIDS NEXT DOOR - OPERATION S.O.D.A.", "Dragon Ball Z - Legendary Super Warriors" };
	for (unsigned sp = 0; sp < sizeof(spines) / sizeof(spines[0]); sp++) {
		for (unsigned i = 0; i < sizeof(real) / sizeof(real[0]); i++) check_one(real[i], spines[sp][0], spines[sp][1]);
		// every length from 1 to the 95 bytes the library stores: wide capitals, words, and words of two-byte letters
		for (int n = 1; n < BB_TITLE_LEN; n++) {
			char t[BB_TITLE_LEN];
			memset(t, 'W', (size_t)n); t[n] = 0;
			check_one(t, spines[sp][0], spines[sp][1]);
			for (int k = 0; k < n; k++) t[k] = k % 6 == 5 && k < n - 1 ? ' ' : (char)('a' + k % 26);
			check_one(t, spines[sp][0], spines[sp][1]);
			for (int k = 0; k < n; k++) t[k] = k % 7 == 6 && k < n - 1 ? ' ' : (char)('A' + k % 26);
			check_one(t, spines[sp][0], spines[sp][1]);
			int k = 0;
			while (k + 2 <= n) { if (k % 10 == 8 && k + 3 <= n) t[k++] = ' '; else { t[k++] = (char)0xc3; t[k++] = (char)0xa9; } }
			t[k] = 0;
			if (k) check_one(t, spines[sp][0], spines[sp][1]);
		}
	}
	// the measure is asked a handful of times a title, not per letter
	int calls = 0;
	shelf_frame_set set;
	shelf_frame_title_set("The Legend of Zelda - Link's Awakening", 100, 10, 180, 38, 20, letters, &calls, &set);
	CHECK(set.lines == 2 && calls == 3, "three measures for a two-line title (%d)", calls);
	CHECK(!shelf_frame_title_set("", 100, 10, 180, 38, 20, letters, NULL, &set) && !shelf_frame_title_set(NULL, 100, 10, 180, 38, 20, letters, NULL, &set), "no title: no lines");
}

// ---- a title on a narrow jewel spine: one line, letters as tall as the spine allows, whole title or its name
static void check_jewel_one(const char *title, float across, float narrow, float track)
{
	shelf_frame_set set;
	const float y0 = 26, len = 154, mid = y0 + len / 2, most = 16, least = 12;
	CHECK(shelf_frame_jewel_title_set(title, mid, y0, len, across, most, least, narrow, track, letters, NULL, &set) == 1, "\"%s\": one line", title);
	const shelf_frame_line *l = &set.line[0];
	size_t n = strlen(l->text), letters_n = 0;
	for (const char *c = l->text; *c; c++) letters_n += ((unsigned char)*c & 0xc0) != 0x80;
	// the whole title, or its name before " - " (whole words, no ellipsis)
	bool whole = !strcmp(l->text, title), name = !strncmp(title, l->text, n) && !strncmp(title + n, " - ", 3);
	CHECK(whole || name, "\"%s\" set as \"%s\"", title, l->text);
	float drawn = letters(NULL, l->text, l->px) * l->squeeze + track * (float)(letters_n - 1);
	CHECK(fabsf(drawn - l->width) < .5f && l->start >= y0 - .01f && l->start + drawn <= y0 + len + .5f,
		"\"%s\": %g..%g inside %g..%g", title, l->start, l->start + drawn, y0, y0 + len);
	CHECK(l->px <= fminf(most, across - 2) + .01f && l->px >= fminf(least, across - 2) - .01f && l->squeeze > 0 && l->squeeze <= 1,
		"\"%s\": %g px, narrowed to %g", title, l->px, l->squeeze);
	// the name alone only when the whole title would end below the least size, narrowed past the rule
	if (name) {
		float full = letters(NULL, title, least) * narrow;
		int all = 0;
		for (const char *c = title; *c; c++) all += ((unsigned char)*c & 0xc0) != 0x80;
		CHECK(full + track * (all - 1) > len, "\"%s\" fits whole, but printed its name", title);
	}
	// a title that fits at full size keeps it, unnarrowed
	if (letters(NULL, title, fminf(most, across - 2)) + track * (float)(letters_n - 1) <= len)
		CHECK(whole && l->px == fminf(most, across - 2) && l->squeeze == 1, "\"%s\" fits: full size", title);
	CHECK(l->across == 0, "one line on the spine's middle");
}
static void check_jewel(void)
{
	static const char *const real[] = { "Atlas", "CTR - Crash Team Racing", "Harvest Moon - Back to Nature",
		"Castlevania - Symphony of the Night", "Final Fantasy Anthology - Final Fantasy VI", "Supercalifragilisticexpialidocious",
		"Final Fantasy Chronicles - Chrono Trigger", "A - B", "- Dash", "Crash Bandicoot 2 - Cortex Strikes Back" };
	static const float spines[] = { 17, 27, 40 };
	static const float narrows[] = { .8f, 1 };
	for (int t = 0; t < 4; t++)
		for (unsigned sp = 0; sp < sizeof(spines) / sizeof(spines[0]); sp++) {
			for (unsigned i = 0; i < sizeof(real) / sizeof(real[0]); i++) check_jewel_one(real[i], spines[sp], narrows[t / 2], (float)(t % 2));
			for (int n = 1; n < BB_TITLE_LEN; n++) {
				char s[BB_TITLE_LEN];
				for (int k = 0; k < n; k++) s[k] = k % 7 == 6 && k < n - 1 ? ' ' : (char)('A' + k % 26);
				s[n] = 0;
				check_jewel_one(s, spines[sp], narrows[t / 2], (float)(t % 2));
				if (n > 8) { memcpy(s + 3, " - ", 3); check_jewel_one(s, spines[sp], narrows[t / 2], (float)(t % 2)); }
			}
		}
	// what the owner's three games print on a 17 px PlayStation spine
	shelf_frame_set set;
	shelf_frame_jewel_title_set("Atlas", 103, 26, 154, 17, 16, 12, .8f, 0, letters, NULL, &set);
	CHECK(set.line[0].px == 15 && set.line[0].squeeze == 1, "Atlas: 15 px letters");
	shelf_frame_jewel_title_set("Final Fantasy Anthology - Final Fantasy VI", 103, 26, 154, 17, 16, 12, .8f, 0, letters, NULL, &set);
	CHECK(!strcmp(set.line[0].text, "Final Fantasy Anthology"), "a long name and subtitle prints the name");
	int calls = 0;
	shelf_frame_jewel_title_set("Castlevania - Symphony of the Night", 103, 26, 154, 17, 16, 12, .8f, 0, letters, &calls, &set);
	CHECK(calls <= 2, "at most two measures a title (%d)", calls);
	CHECK(!shelf_frame_jewel_title_set("", 1, 1, 1, 17, 16, 12, .8f, 0, letters, NULL, &set) && !shelf_frame_jewel_title_set(NULL, 1, 1, 1, 17, 16, 12, .8f, 0, letters, NULL, &set), "no title");
}

// ---- a title in fixed bitmap sizes: the largest that fits, the name before " - ", then narrowed
static float steps(void *ctx, const char *text, int size)
{
	int *calls = ctx;
	if (calls) (*calls)++;
	return letters(NULL, text, 15 - 2 * (float)size);   // sizes 15, 13, 11, 9 px
}
static void check_steps_one(const char *title)
{
	shelf_frame_set set;
	const float y0 = 26, len = 154, mid = y0 + len / 2;
	CHECK(shelf_frame_jewel_steps_set(title, mid, y0, len, 4, steps, NULL, &set) == 1, "\"%s\": one line", title);
	const shelf_frame_line *l = &set.line[0];
	size_t n = strlen(l->text);
	int s = (int)l->px;
	bool whole = !strcmp(l->text, title), name = !strncmp(title, l->text, n) && !strncmp(title + n, " - ", 3);
	CHECK(whole || name, "\"%s\" set as \"%s\"", title, l->text);
	CHECK(s >= 0 && s < 4 && l->px == (float)s, "\"%s\": a size of the face (%g)", title, l->px);
	float drawn = steps(NULL, l->text, s) * l->squeeze;
	CHECK(fabsf(drawn - l->width) < .5f && l->start >= y0 - .01f && l->start + drawn <= y0 + len + .5f, "\"%s\": inside the span", title);
	// the largest size: no larger one fits what is printed, and the whole title fits at no size when its name prints
	if (l->squeeze == 1) for (int k = 0; k < s; k++) CHECK(steps(NULL, l->text, k) > len, "\"%s\": size %d fits", title, k);
	else CHECK(s == 3 && steps(NULL, l->text, 3) > len, "\"%s\": narrowed only at the smallest size", title);
	if (name) CHECK(steps(NULL, title, 3) > len, "\"%s\" fits whole at the smallest size, but printed its name", title);
}
static void check_steps(void)
{
	static const char *const real[] = { "ATLAS", "CTR - CRASH TEAM RACING", "HARVEST MOON - BACK TO NATURE",
		"CASTLEVANIA - SYMPHONY OF THE NIGHT", "FINAL FANTASY ANTHOLOGY - FINAL FANTASY VI", "SUPERCALIFRAGILISTICEXPIALIDOCIOUS", "A - B", "- DASH" };
	for (unsigned i = 0; i < sizeof(real) / sizeof(real[0]); i++) check_steps_one(real[i]);
	for (int n = 1; n < BB_TITLE_LEN; n++) {
		char s[BB_TITLE_LEN];
		for (int k = 0; k < n; k++) s[k] = k % 7 == 6 && k < n - 1 ? ' ' : (char)('A' + k % 26);
		s[n] = 0;
		check_steps_one(s);
		if (n > 8) { memcpy(s + 3, " - ", 3); check_steps_one(s); }
	}
	shelf_frame_set set;
	shelf_frame_jewel_steps_set("ATLAS", 103, 26, 154, 4, steps, NULL, &set);
	CHECK(set.line[0].px == 0 && set.line[0].squeeze == 1, "ATLAS: the largest size");
	CHECK(!shelf_frame_jewel_steps_set("", 1, 1, 1, 4, steps, NULL, &set) && !shelf_frame_jewel_steps_set("A", 1, 1, 1, 0, steps, NULL, &set), "no title, no sizes");
}

// ---- the PlayStation spine capitals as built (spine_caps_font.h) and how a title is set in them
#ifndef BB_MENU_TEXT_CONST
#define BB_MENU_TEXT_CONST
#endif
#include "spine_caps_font.h"
#include "spine_caps_layout.h"
typedef struct { int n, x[BB_TITLE_LEN], g[BB_TITLE_LEN]; } caps_run;
static void caps_note(void *ctx, int g, int x)
{
	caps_run *r = ctx;
	r->g[r->n] = g;
	r->x[r->n++] = x;
}
static void check_caps(void)
{
	static const char *const titles[] = { "ATLAS", "CTR - CRASH TEAM RACING", "HARVEST MOON - BACK TO NATURE", "POK\xc3\x89MON & CO. (2)!" };
	unsigned nibbles = 0;
	for (int s = 0; s < SPINE_CAPS_SIZES; s++) {
		const spine_caps_size *z = &spine_caps_size_table[s];
		CHECK(z->h == SPINE_CAPS_ABOVE + z->cap + 3 && (s == 0 || z->cap < spine_caps_size_table[s - 1].cap), "size %d: rows, largest first", s);
		for (int g = 0; g < SPINE_CAPS_CHARS; g++) {
			CHECK(z->cell[g].w > 0 && z->cell[g].x + z->cell[g].w <= SPINE_CAPS_TEX_W && z->cell[g].y + z->h <= SPINE_CAPS_TEX_H,
				"size %d glyph %d inside the texture", s, g);
			nibbles += (unsigned)z->cell[g].w * z->h;
		}
		// two words: the gap between them at least 3 texels and at least twice the letter gap; a hyphen keeps it both sides
		caps_run r = { 0 };
		int w = spine_caps_set(z, "AB CD", caps_note, &r);
		CHECK(r.n == 4, "four letters");
		int word = r.x[2] - (r.x[1] + z->cell[r.g[1]].w), letter = r.x[1] - (r.x[0] + z->cell[r.g[0]].w);
		CHECK(word >= 3 && word >= 2 * letter && letter >= 1, "size %d: word gap %d, letter gap %d", s, word, letter);
		CHECK(w == r.x[3] + z->cell[r.g[3]].w, "the width is first ink to last");
		memset(&r, 0, sizeof(r));
		spine_caps_set(z, "A - B", caps_note, &r);
		CHECK(r.n == 3 && r.x[1] - (r.x[0] + z->cell[r.g[0]].w) == z->space && r.x[2] - (r.x[1] + z->cell[r.g[1]].w) == z->space,
			"size %d: the hyphen a word gap from both words", s);
		CHECK(spine_caps_set(z, "  AB  ", NULL, NULL) == spine_caps_set(z, "AB", NULL, NULL), "spaces at the ends set nothing");
		// the real titles: every character found, every letter gap the same, no letters touching
		for (unsigned t = 0; t < sizeof(titles) / sizeof(titles[0]); t++) {
			memset(&r, 0, sizeof(r));
			spine_caps_set(z, titles[t], caps_note, &r);
			int letters = 0;
			for (const unsigned char *c = (const unsigned char *)titles[t]; *c; c++) letters += *c != ' ' && (*c & 0xc0) != 0x80;
			CHECK(r.n == letters, "size %d \"%s\": %d of %d letters set", s, titles[t], r.n, letters);
			for (int i = 1; i < r.n; i++) {
				int gap = r.x[i] - (r.x[i - 1] + z->cell[r.g[i - 1]].w);
				CHECK(gap == SPINE_CAPS_LETTER_GAP || gap == z->space, "size %d \"%s\": gap %d after letter %d", s, titles[t], gap, i - 1);
			}
		}
	}
	size_t cov_size = 0;
	unsigned char *cov = slurp("assets/romfs/font/spine_caps.cov", &cov_size);
	CHECK(cov && cov_size == SPINE_CAPS_COVER_LEN && (nibbles + 1) / 2 == SPINE_CAPS_COVER_LEN,
		"coverage file matches glyph nibble count (%zu of %u bytes)", cov_size, (nibbles + 1) / 2);
	free(cov);
	int bytes;
	CHECK(spine_caps_glyph((const unsigned char *)"a", &bytes) < 0 && spine_caps_glyph((const unsigned char *)"\xc3\x89", &bytes) == SPINE_CAPS_CHARS - 1 && bytes == 2,
		"capitals only; \xc3\x89 is the last glyph");
}

// ---- on the shelf: the close-up camera along a shelf of this box
static void check_shelf(const room_file *room)
{
	room_case_geo g;
	CHECK(room_case_section(room, 0, &g), "the room has a bookcase");
	// every box, set back to the spine plane, ends clear of the cubby's back (room_case_mesh: back at depth - 8),
	// with 2 mm of air: the deeper shelf must never push a box through the wood
	// the far view stands its picture of the boxes and its bookend with the real boxes: at most 5 mm before their
	// spines, never behind them (0.9.5's bookend stayed at 8 mm when the boxes moved back: 33 mm ahead of them)
	CHECK(ROOM_FAR_BOXES_Z >= UI_SHELF_SPINE_Z_MM && ROOM_FAR_BOXES_Z <= UI_SHELF_SPINE_Z_MM + 5, "far boxes at %.0f mm, spines at %.0f mm",
	      (double)ROOM_FAR_BOXES_Z, (double)UI_SHELF_SPINE_Z_MM);
	CHECK(ROOM_FAR_BOOKEND_Z >= UI_SHELF_SPINE_Z_MM && ROOM_FAR_BOOKEND_Z <= UI_SHELF_SPINE_Z_MM + 5, "far bookend at %.0f mm, spines at %.0f mm",
	      (double)ROOM_FAR_BOOKEND_Z, (double)UI_SHELF_SPINE_Z_MM);
	const float *c = room_anchor(room, "case");
	float back = (c && c[6] > 40 ? c[6] : 200) - 8;
	for (int i = 0; i < TABLES; i++)
		for (int k = 0; k < table[i].n; k++)
			CHECK(UI_SHELF_SPINE_Z_MM + table[i].rows[k].width + 2 <= back, "%s: a %.0f mm deep box from %.0f mm hits the cubby's back at %.0f mm",
			      table[i].name, table[i].rows[k].width, UI_SHELF_SPINE_Z_MM, back);
	for (int i = 0; i < TABLES; i++)
		for (int k = 0; k < table[i].n; k++) {
			const bb_package *r = &table[i].rows[k];
			float h = r->height + .5f, t = r->depth + .5f;   // the shelf rounds both to close-up pixels (under half a mm)
			// the box stands under the board above, clear of the strip light (9 mm)
			CHECK(h <= g.top - g.base - 9, "%s: a %.0f mm box in a %.0f mm cubby", table[i].name, h, g.top - g.base);
			// every camera position along the shelf, both eyes at the slider's most, the chosen box tipped forward
			for (float x = g.xl; x <= g.xr; x += (g.xr - g.xl) / 64) {
				room_pose p = room_section_pose(room, x, g.base, h, 0, 0);
				for (int eye = -1; eye <= 1; eye++) {
					float m[16];
					room_camera(&p, eye * p.eye * .5f, m, NULL, NULL, NULL);
					// standing in its place (spines UI_SHELF_SPINE_Z_MM behind the front edge), and chosen: drawn forward by the tip
					for (int tipped = 0; tipped < 2; tipped++) {
						bounds b = none;
						for (int c = 0; c < 4; c++) {
							float q[3] = { x + (c & 1 ? t : -t) / 2, g.base + (c & 2 ? h : 0), tipped ? UI_SHELF_SPINE_Z_MM - UI_SHELF_TIP_MM : UI_SHELF_SPINE_Z_MM };
							grow(&b, m, q);
						}
						// air above the box; its foot on the board at the picture's lower edge (the chosen box's
						// foot, nearer the camera, may sit up to 4 px under it: the board's lip is there)
						CHECK(b.ok && b.y0 >= 6 && b.y1 <= (tipped ? 244 : 240) && b.x0 >= 0 && b.x1 <= 400,
							"%s at x %.0f eye %d tipped %d: spine at %.1f..%.1f x, %.1f..%.1f y", table[i].name, x, eye, tipped, b.x0, b.x1, b.y0, b.y1);
					}
				}
			}
		}
}

// ---- spine prints: a full shelf of thick boxes keeps full-size prints on one 512 atlas
static void check_cells(const room_file *room)
{
	room_case_geo g;
	if (!room_case_section(room, 0, &g)) return;
	for (int i = 0; i < TABLES; i++) {
		const bb_package *r = table[i].rows;
		float s = fminf(1.6f, 200 / r->height);   // close-up px per mm (shelf.h)
		int px = (int)lroundf(r->depth * s), high = (int)lroundf(r->height * s);
		int cells = (512 / px) * (512 / high);     // one atlas at the natural size (shelf_scene_spines.c cells_for)
		int need = shelf_frame_cells(1024, r->depth, g.inner, 33);
		CHECK(need <= cells, "%s: %d prints of %d px needed at once, one atlas holds %d", table[i].name, need, px, cells);
		// and every box a cubby can show has a print
		CHECK(need >= (int)(g.inner / (r->depth + 2)) + 2 || need == 33, "%s: %d prints for a %.0f mm cubby", table[i].name, need, g.inner);
	}
	CHECK(shelf_frame_cells(0, 0, 400, 33) == 1 && shelf_frame_cells(5, 24, 400, 33) == 5 && shelf_frame_cells(500, 10.5f, 0, 33) == 33, "bounds");
}

// ---- in the hands: every clip that holds a case of this box's kind
static void case_bounds(const hands_frame *fr, const float cam[6], const float thw[3], bounds *out)
{
	room_pose p = { { cam[0], cam[1], cam[2] }, { cam[3], cam[4], cam[5] }, 600, 12, fmaxf(cam[5] - cam[2], 1) };
	float m[16];
	room_camera(&p, 0, m, NULL, NULL, NULL);
	const float *o = fr->obj[HANDS_CASE];
	*out = none;
	// the case in its own space: thickness across x, its height up from its foot, its width across z (hands.c)
	for (int c = 0; c < 8; c++) {
		float l[3] = { (c & 1 ? thw[0] : -thw[0]) / 2, c & 2 ? thw[1] : 0, (c & 4 ? thw[2] : -thw[2]) / 2 }, q[3];
		for (int a = 0; a < 3; a++) q[a] = o[a * 4] * l[0] + o[a * 4 + 1] * l[1] + o[a * 4 + 2] * l[2] + o[a * 4 + 3];
		grow(out, m, q);
	}
}
static void check_hands(const hands_file *f, const char *file)
{
	int held = 0;
	for (int i = 0; i < TABLES; i++)
		for (int k = 0; k < table[i].n; k++) {
			const bb_package *r = &table[i].rows[k];
			bool carton = r->style != BB_PACKAGE_CASE;
			for (unsigned ci = 0; ci < f->nclip; ci++) {
				const hands_clip *c = &f->clip[ci];
				if (c->box == HANDS_BOX_NONE || c->thw[1] <= 0 || hands_box_is_case(c->box) == carton) continue;
				// the case keeps the clip's thickness here: the hand's grip, not the camera, answers to it
				float thw[3] = { c->thw[0], r->height, r->width };
				float scale = shelf_frame_scale(thw, c->thw);
				if (r->width <= c->thw[2] && r->height <= c->thw[1]) CHECK(scale == 1, "%s in %s: a box no larger than the clip's keeps its camera", table[i].name, c->name);
				float seconds = hands_clip_seconds(f, c);
				for (int step = 0; step <= 48; step++) {
					hands_frame fr;
					hands_sample(f, c, seconds * step / 48, &fr);
					if (!(fr.objects & (1u << HANDS_CASE))) continue;
					float cam[6], foot[3] = { fr.obj[HANDS_CASE][3], fr.obj[HANDS_CASE][7], fr.obj[HANDS_CASE][11] };
					bounds made, now;
					case_bounds(&fr, fr.cam, c->thw, &made);            // the clip's own box and camera
					memcpy(cam, fr.cam, sizeof(cam));
					shelf_frame_rig(cam, foot, scale);
					case_bounds(&fr, cam, thw, &now);                    // this box, the camera stood back
					if (!made.ok) continue;
					held++;
					// never further out of the picture than the box the clip was made for
					CHECK(now.ok && now.x0 >= made.x0 - .5f && now.x1 <= made.x1 + .5f && now.y0 >= made.y0 - .5f && now.y1 <= made.y1 + .5f,
						"%s (%s) %s at %d/48: %.1f..%.1f x %.1f..%.1f, the clip's box %.1f..%.1f x %.1f..%.1f", table[i].name, file, c->name, step,
						now.x0, now.x1, now.y0, now.y1, made.x0, made.x1, made.y0, made.y1);
					// held still (the hold clips): whole in the picture, with air above and below
					if (!strncmp(c->name, "hold", 4))
						CHECK(now.y0 >= 8 && now.y1 <= 232 && now.x0 >= 8 && now.x1 <= 392,
							"%s (%s) %s at %d/48: held at %.1f..%.1f x %.1f..%.1f", table[i].name, file, c->name, step, now.x0, now.x1, now.y0, now.y1);
				}
			}
		}
	CHECK(held > 100, "%s: clips with a case were checked (%d frames)", file, held);
}

int main(void)
{
	check_table();
	check_cover();
	check_title();
	check_set();
	check_jewel();
	check_steps();
	check_caps();
	size_t size;
	void *data = slurp("assets/romfs/room/room.bbr", &size);
	room_file room;
	char err[64] = "";
	CHECK(data && room_parse(&room, data, size, err, sizeof(err)), "room.bbr: %s", err);
	if (!fails) check_shelf(&room);
	if (!fails) check_cells(&room);
	static const char *const hands[] = { "assets/romfs/room/hands.bbh", "assets/romfs/room/case-motion.bbh" };
	for (int i = 0; i < 2; i++) {
		void *h = slurp(hands[i], &size);
		hands_file f;
		CHECK(h && hands_parse(&f, h, size, err, sizeof(err)), "%s: %s", hands[i], err);
		if (h && !fails) check_hands(&f, hands[i]);
		free(h);
	}
	free(data);
	if (fails) { printf("shelf-frame: %d failed\n", fails); return 1; }
	printf("shelf-frame: ok (%d package tables)\n", TABLES);
	return 0;
}
