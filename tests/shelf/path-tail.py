#!/usr/bin/env python3
"""Exercise the Room catalog card with an empty or unavailable collection."""
from pathlib import Path
import os
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root/'tests/look_equivalence'))
from extract import function

source = (root/'app/ui/shelf_scene_draw.c').read_text()
end = source.index('} category_sheet;') + len('} category_sheet;')
start = source.rindex('typedef struct {', 0, end)
card = source[start:end] + '\n' + '\n'.join(
    function(source, name) for name in ('category_row', 'category_card', 'shelf_bottom')
)
code = r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "app_config.h"
#include "shelf.h"
#include "ui.h"
#include "ui_format.h"
#include "ui_pause.h"

static flist_t category_paper;
static char bb_unreadable_dir[512];
static const char *expected;
static bool empty, drew;
psx3d_config g_cfg;

void ui_card_update(flist_t *f, int selected, int rows)
{
 assert(f == &category_paper && selected == 0 && rows == (empty ? 2 : 1));
}

void ui_card_draw(const flist_t *f, int rows, int selected,
                  void (*item)(int, void *, ui_card_row_t *), void *data, const ui_card_t *card)
{
 ui_card_row_t first;
 item(0, data, &first);
 assert(f == &category_paper && selected == 0);
 assert(!strcmp(card->title, "Collection"));
 assert(!strcmp(first.label, "Favorites") && first.icon == UI_ICON_STAR);
 if (empty) {
  ui_card_row_t help;
  assert(rows == 2 && !card->notice);
  item(1, data, &help);
  assert(!strcmp(help.label, expected) && help.icon == UI_ICON_NONE);
 } else {
  assert(rows == 1 && !strcmp(card->notice, expected));
 }
 drew = true;
}

int ui_fit_lines(C2D_Font f, const char *text, float size, float min, float width,
                 int max, ui_fit_line *out, float *out_size)
{
 (void)f; (void)size; (void)min; (void)width; (void)out_size;
 assert(max >= 1 && strlen(text) < sizeof(*out));
 strcpy(*out, text);
 return 1;
}

static void shelf_game_art(void *ud) { (void)ud; assert(0); }
void ui_room_card_art(const char *title, void (*draw)(void *), void *ud)
{ (void)title; (void)draw; (void)ud; assert(0); }
void ui_room_card_text(const char *title, const char *scope, const char *body, int page)
{ (void)title; (void)scope; (void)body; (void)page; assert(0); }
''' + card + r'''
int main(int argc, char **argv)
{
 assert(argc == 3);
 shelf_row favorites = {.name = "Favorites"};
 shelf_view view = {.rows = &favorites, .nrows = 1, .level = SHELF_ALL};
 snprintf(g_cfg.games_dir, sizeof(g_cfg.games_dir), "sdmc:/roms");
 expected = "Put games in /roms. Hold Y to look again.";
 empty = true;
 shelf_bottom(&view);
 assert(drew);
 snprintf(bb_unreadable_dir, sizeof(bb_unreadable_dir), "%s", argv[1]);
 expected = argv[2];
 drew = false;
 shelf_bottom(&view);
 assert(drew);
 empty = false;
 view.total = 1;
 drew = false;
 shelf_bottom(&view);
 assert(drew);
}
'''
with tempfile.TemporaryDirectory(dir=os.environ.get('TMPDIR')) as tmp:
    p = Path(tmp)
    (p/'check.c').write_text(code)
    includes = ['tests/app/host', 'include/breadbox', 'app/ui', 'core/deps/libretro-common/include']
    subprocess.run(['cc', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    *(f'-I{root/directory}' for directory in includes),
                    str(p/'check.c'), '-o', str(p/'check')], check=True)
    for char in ['a', 'é', '麵', '🍞']:
        subprocess.run([str(p/'check'), 'sdmc:/'+char*80, "Can't read: ..."+char*24], check=True)
    print('Room catalog card PASS: Favorites stays selectable above help, unreadable paths retain whole UTF-8 endings')
