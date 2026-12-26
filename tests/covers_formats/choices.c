#include "box_picker.h"
#include <assert.h>
#include <string.h>

int main(void)
{
	box_choices c = {.count = 1, .matches = {"Online"}, .online = {"match.png"}};
	for (int face = BOX_FRONT; face <= BOX_BACK; face++) {
		c.face = face;
		box_files *files = &c.faces[face];
		files->count = 2;
		strcpy(files->files[0], "sdmc:/roms/Game.jpg");
		strcpy(files->files[1], "sdmc:/roms/covers/Game.bmp");
		int first = face == BOX_FRONT ? 2 : 1;
		assert(art_total(&c) == first + 3);
		assert(!strcmp(art_name(&c, face, 0), "Automatic"));
		if (face == BOX_FRONT) {
			assert(!strcmp(art_name(&c, face, 1), "Online"));
			art_path(&c, 1);
			assert(!strcmp(c.selected, "match.png"));
		}
		assert(!strcmp(art_name(&c, face, first), "Game.jpg"));
		assert(!strcmp(art_name(&c, face, first + 1), "covers/Game.bmp"));
		art_path(&c, first + 1);
		assert(!strcmp(c.selected, files->files[1]));
		assert(!strcmp(art_name(&c, face, first + 2), "Browse SD card"));
		art_path(&c, first + 2);
		assert(!*c.selected);
		art_path(&c, first);
		art_path(&c, 0);
		assert(!*c.selected);
	}
}
