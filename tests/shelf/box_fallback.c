#include "box_fallback.h"
#include "bb_packages.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static void test_title(const char *title, int width)
{
	box_front_title fit;
	const int height = 148;
	box_front_fit(title, width, height, &fit);
	assert(fit.lines > 0 && fit.lines <= BOX_TITLE_LINES);
	assert(fit.height <= height && fit.scale > 0 && fit.scale <= 256);
	int pos = 0;
	for (int i = 0; i < fit.lines; i++) {
		assert(fit.width[i] * fit.squeeze[i] / 256 <= width);
		while (fit.text[pos] == ' ') pos++;
		if (fit.text[pos] == ':' && fit.text[pos + 1] == ' ' && pos < fit.start[i]) pos += 2;
		if (fit.text[pos] == '-' && fit.text[pos + 1] == ' ' && pos < fit.start[i]) pos += 2;
		assert(pos == fit.start[i]);
		pos += fit.length[i];
	}
	while (fit.text[pos] == ' ') pos++;
	assert(!fit.text[pos]);
}

int main(void)
{
	const bb_package jewel = BB_PACKAGE_JEWEL_CASE, advance = BB_PACKAGE_GBA_CARTON;
	const bb_package pocket = BB_PACKAGE_GB_CARTON, upright = BB_PACKAGE_NES_CARTON;
	const bb_package plain = BB_PACKAGE_PLAIN_CARTON;
	assert(box_front_choose(jewel.fallback_front, false, true) == BOX_FRONT_JEWEL);
	assert(box_front_choose(advance.fallback_front, false, true) == BOX_FRONT_CARTON);
	assert(box_front_choose(pocket.fallback_front, false, true) == BOX_FRONT_NONE);
	assert(box_front_choose(upright.fallback_front, false, true) == BOX_FRONT_NONE);
	assert(box_front_choose(plain.fallback_front, false, true) == BOX_FRONT_NONE);
	assert(box_front_choose(advance.fallback_front, false, false) == BOX_FRONT_NONE);
	assert(box_front_choose(advance.fallback_front, true, true) == BOX_FRONT_NONE);
	assert(box_front_choose(jewel.fallback_front, true, true) == BOX_FRONT_NONE);

	static const char *titles[] = {
		"I", "Moss", "Lantern Hollow", "Advance Wars", "Pokémon Emerald Version",
		"Kingdom Hearts: Chain of Memories", "The Legend of Zelda: The Minish Cap",
		"SupercalifragilisticexpialidociousSupercalifragilisticexpialidocious",
		"星のカービィ 2", "R-Type Delta", "Mega Man Battle Network 6: Cybeast Gregar",
		"Kirby: Nightmare in Dream Land",
	};
	static unsigned char font[42668];
	static uint32_t pixels[BOX_FRONT_EDGE * BOX_FRONT_EDGE];
	FILE *f = fopen("assets/romfs/font/box_caps.cov", "rb");
	assert(f && fread(font, 1, sizeof(font), f) == sizeof(font));
	fclose(f);
	for (unsigned i = 0; i < sizeof(titles) / sizeof(*titles); i++) {
		test_title(titles[i], 163);
		test_title(titles[i], 183);
		for (int style = BOX_FRONT_JEWEL; style <= BOX_FRONT_CARTON; style++)
			assert(box_front_paint(style, titles[i], font, sizeof(font), pixels));
	}
	box_front_title reference;
	static uint32_t blank[BOX_FRONT_EDGE * BOX_FRONT_EDGE];
	assert(box_front_paint(BOX_FRONT_CARTON, "", font, sizeof font, blank));
	assert(box_front_paint(BOX_FRONT_CARTON, "星のカービィ 三国志 한국어", font, sizeof font, pixels));
	assert(!memcmp(blank, pixels, sizeof pixels));
	box_front_fit("ABC三国志2?", 178, 153, &reference);
	assert(!strcmp(reference.text, "ABC2?"));
	box_front_fit("Lantern Hollow", 178, 153, &reference);
	assert(reference.lines == 2 && reference.size[0] == 0 && reference.size[1] == 0);
	assert(reference.width[0] == 148 && reference.width[1] == 139);
	assert(reference.gap == 13 && reference.height == 73);
	box_front_fit("Kingdom Hearts: Chain of Memories", 178, 153, &reference);
	assert(reference.lines > 2 && reference.size[reference.lines - 1] == reference.size[0] + 1);

	box_front_title normalized;
	box_front_fit("Pokémon’s “Élite” – A—B… 2×3", 163, 148, &normalized);
	assert(!strcmp(normalized.text, "POKÉMON'S \"ÉLITE\" - A-B... 2X3"));
	test_title("Pokémon’s “Élite” – A—B… 2×3", 163);
	test_title("ÉÉÉÉÉÉÉÉÉÉÉÉÉÉÉÉÉÉÉÉÉÉÉÉÉÉÉÉÉÉÉÉÉÉÉÉÉÉÉÉÉÉÉÉ", 163);
	assert(box_front_paint(BOX_FRONT_CARTON, normalized.text, font, sizeof(font), pixels));

	// Count the painted lines of an unbroken word, excluding the carton band.
	char unbroken[65];
	memset(unbroken, 'W', sizeof(unbroken) - 1);
	unbroken[sizeof(unbroken) - 1] = 0;
	assert(box_front_paint(BOX_FRONT_CARTON, unbroken, font, sizeof(font), pixels));
	int painted = 0;
	bool previous_ink = false;
	for (int y = 0; y < BOX_FRONT_EDGE; y++) {
		bool ink = false;
		for (int x = BOX_FRONT_EDGE / 3; x < BOX_FRONT_EDGE; x++)
			ink |= pixels[y * BOX_FRONT_EDGE + x] >> 24 > 160;
		painted += ink && !previous_ink;
		previous_ink = ink;
	}
	assert(painted == BOX_TITLE_LINES);

	char longest[BOX_TITLE_BYTES];
	memset(longest, 'W', sizeof(longest) - 1);
	longest[sizeof(longest) - 1] = 0;
	test_title(longest, 163);
	assert(box_front_paint(BOX_FRONT_CARTON, longest, font, sizeof(font), pixels));
	assert(!box_front_paint(BOX_FRONT_NONE, "Moss", font, sizeof(font), pixels));
	puts("Generated box selection, artwork and title fit passed");
}
