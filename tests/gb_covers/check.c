#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gb_boxart.h"
#include "../../systems/common/cart_zip_art.h"

static int record_name(const char *name, const char *code, char out[][BOXART_NAME], int max)
{
 (void)code;
 assert(max>0);
 snprintf(out[0],BOXART_NAME,"%s",name);
 return 1;
}

int main(void)
{
	char names[BOXART_MAX_CANDIDATES][BOXART_NAME];
	int n;

	/* Exact Issue #28 player filenames against real assets/romfs/covers/{gb,gbc}-names.txt. */
	n = gb_boxart_candidates("roms/Wario Land 3.gbc", NULL, names, 3);
	assert(n >= 1 && !strcmp(names[0], "Wario Land 3 (World) (En,Ja)"));
	printf("Wario Land 3.gbc -> %s\n", names[0]);

	n = gb_boxart_candidates("roms/Wario Land 2.gbc", NULL, names, 3);
	assert(n >= 1 && !strcmp(names[0], "Wario Land 2 (USA, Europe) (SGB Enhanced) (GB Compatible)"));
	printf("Wario Land 2.gbc -> %s\n", names[0]);

	n = gb_boxart_candidates("roms/Wario Land 2.gb", NULL, names, 3);
	assert(n >= 1 && !strcmp(names[0], "Wario Land II (USA, Europe) (SGB Enhanced)"));
	printf("Wario Land 2.gb -> %s\n", names[0]);

	n = gb_boxart_candidates("roms/Wario Land.gb", NULL, names, 3);
	assert(n >= 1 && !strcmp(names[0], "Wario Land - Super Mario Land 3 (World)"));
	printf("Wario Land.gb -> %s\n", names[0]);

	n = gb_boxart_candidates("roms/The Legend of Zelda Oracle of Seasons.gbc", NULL, names, 3);
	assert(n >= 1 && !strcmp(names[0], "Legend of Zelda, The - Oracle of Seasons (USA, Australia)"));
	printf("The Legend of Zelda Oracle of Seasons.gbc -> %s\n", names[0]);

	n = gb_boxart_candidates("roms/The Legend of Zelda Oracle of Ages.gbc", NULL, names, 3);
	assert(n >= 1 && !strcmp(names[0], "Legend of Zelda, The - Oracle of Ages (USA, Australia)"));
	printf("The Legend of Zelda Oracle of Ages.gbc -> %s\n", names[0]);

	n = gb_boxart_candidates("roms/The Legend of Zelda Link's Awakening DX.gbc", NULL, names, 3);
	assert(n >= 1 && !strcmp(names[0], "Legend of Zelda, The - Link's Awakening DX (USA, Europe) (SGB Enhanced) (GB Compatible)"));
	printf("The Legend of Zelda Link's Awakening DX.gbc -> %s\n", names[0]);

	/* Cross-DB fallback: GBC game with .gb extension finds GBC DB entry with 1| tag. */
	n = gb_boxart_candidates("roms/The Legend of Zelda Link's Awakening DX.gb", NULL, names, 3);
	assert(n >= 1 && !strcmp(names[0], "1|Legend of Zelda, The - Link's Awakening DX (USA, Europe) (SGB Enhanced) (GB Compatible)"));

	/* Cross-DB fallback: GB game with .gbc extension finds GB DB entry with 0| tag. */
	n = gb_boxart_candidates("roms/Super Mario Land (World).gbc", NULL, names, 3);
	assert(n >= 1 && !strcmp(names[0], "0|Super Mario Land (World)"));

	/* Alias lookup still runs before exact fallback. */
	n = gb_boxart_candidates("roms/Aerostar (Japan) (En).gb", NULL, names, 3);
	assert(n >= 1 && !strcmp(names[0], "Aerostar (Japan)"));

	n = gb_boxart_candidates("roms/Super Breakout (USA) (GB Compatible).gbc", NULL, names, 3);
	assert(n >= 1 && !strcmp(names[0], "Super Breakout! (USA) (GB Compatible)"));

	/* Unknown title falls back cleanly to sanitized stem. */
	n = gb_boxart_candidates("roms/Totally Unknown & Homebrew.gb", NULL, names, 3);
	assert(n == 1 && !strcmp(names[0], "Totally Unknown _ Homebrew"));

	/* NES names table sanity check. */
	n = boxart_candidates(NES_BOXART_NAMES, "", "Super Mario Bros 3", NULL, names, 3);
	assert(n >= 1 && !strcmp(names[0], "Super Mario Bros. 3 (USA)"));
	n = boxart_candidates(NES_BOXART_NAMES, "", "The Legend of Zelda", NULL, names, 3);
	assert(n >= 1 && !strcmp(names[0], "Legend of Zelda, The (USA)"));

	assert(cart_zip_art("Console Game [USA].zip",NULL,names,3,false,record_name)==2);
	assert(!strcmp(names[0],"Another Game [Rev 1].NES"));
	assert(!strcmp(names[1],"Console Game [USA].NES"));

	/* Bounds and unsupported extensions. */
	assert(gb_boxart_candidates("roms/readme.txt", NULL, names, 3) == 0);
	n = gb_boxart_candidates("Outer Game [Rev 1].zip", NULL, names, 3);
	assert(n >= 2 && !strncmp(names[0], "1|Wario Land 3", 14));
	assert(strstr(names[n-1], "Outer Game"));
	assert(gb_boxart_candidates("roms/game.zip", NULL, names, 3) == 0);
	assert(gb_boxart_candidates("roms/.gb", NULL, names, 3) == 0);
	assert(gb_boxart_candidates(NULL, NULL, names, 3) == 0);
	assert(gb_boxart_candidates("roms/Wario Land 3.gbc", NULL, names, 0) == 0);

	puts("GB/GBC/NES boxart candidates PASS");
	return 0;
}
