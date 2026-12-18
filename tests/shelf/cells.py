#!/usr/bin/env python3
"""Exercise production spine-cell sizing, including the empty Favorites row."""
from pathlib import Path
import os
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
src = (root / 'app/ui/shelf_scene_spines.c').read_text()
a = src.index('static int px_of(')
b = src.index('static int spine_width(', a)
with tempfile.TemporaryDirectory(prefix='shelf-cells-') as td:
    p = Path(td) / 'cells.c'
    p.write_text(r'''
#include <assert.h>
#include <stdbool.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
typedef unsigned u32;
#define K 2
#define ATLAS 512
#define MAX_CELLS 64
#define ROOM_BOXES 31
typedef struct { float t; } shelf_box;
typedef struct { int n; shelf_box *box; float hmax, s; } shelf_row;
static struct { unsigned layout; shelf_row rows[1]; } view, *shelf_scene_view = &view;
static struct {
 int cell_row, cw, ch, cols, per_atlas, cells, atlases;
 unsigned cell_key;
 bool compact;
 int cell[MAX_CELLS];
} shelf_scene_state;
int shelf_frame_cells(int boxes, float thinnest, float cubby, int most);   /* the production rule (app/ui/shelf_frame.c) */
#define CUBBY_MM 460   /* the shipped bookcase's cubby, inside */
static bool shelf_scene_live(void) { return true; }   /* the cells of a live scene (shelf_scene.c) */
static int shelf_scene_cells_needed(const shelf_row *r)
{
 float thinnest = 0;
 for (int i = 0; i < r->n; i++) if (!i || r->box[i].t < thinnest) thinnest = r->box[i].t;
 return shelf_frame_cells(r->n, thinnest, CUBBY_MM, ROOM_BOXES + 2);
}
''' + src[a:b] + r'''
int main(void) {
 shelf_box box[] = {{16}, {25}};
 for (int empty = 0; empty < 2; empty++) {
  for (int atlases = 1; atlases <= 2; atlases++) {
   shelf_scene_state.cell_row = -1; shelf_scene_state.atlases = atlases;
   shelf_scene_view->layout++;
   shelf_scene_view->rows[0] = (shelf_row){empty ? 0 : 2, box, empty ? 0 : 180, .8f};
   cells_for(0);
   assert(shelf_scene_state.cw >= K && shelf_scene_state.ch >= K);
   assert(shelf_scene_state.per_atlas > 0 && shelf_scene_state.cells > 0 && shelf_scene_state.cells <= MAX_CELLS);
   assert(shelf_scene_state.cell_row == 0 && shelf_scene_state.cell_key == shelf_scene_view->layout);
   cells_for(0); // cached dimensions remain valid
  }
 }
 shelf_box thick[1024];for(int i=0;i<1024;i++)thick[i].t=i==512?300:10.5f;
 shelf_scene_state.cell_row=-1;shelf_scene_state.atlases=1;shelf_scene_view->layout++;
 shelf_scene_view->rows[0]=(shelf_row){1024,thick,125,1};cells_for(0);
 assert(shelf_scene_state.compact && shelf_scene_state.cells>=ROOM_BOXES+2); // natural 160x250 grid has only six cells
 /* a full shelf of cartons (24 mm at 1.6 px a mm, one atlas): what a cubby can show fits at the natural 38 px */
 static shelf_box cartons[300];for(int i=0;i<300;i++)cartons[i].t=23.75f;
 shelf_scene_state.cell_row=-1;shelf_scene_state.atlases=1;shelf_scene_view->layout++;
 shelf_scene_view->rows[0]=(shelf_row){300,cartons,125,1.6f};cells_for(0);
 {
  /* 22 prints are asked for (18 fit a cubby, 4 spare), not the draw bound's 33: each cell is as wide as 22 allow
   * (this harness bakes at K = 2, so even 22 share the atlas; on the console, K = 1, they keep their 38 px) */
  int need=shelf_scene_cells_needed(&shelf_scene_view->rows[0]),rows=ATLAS/shelf_scene_state.ch,cols=(need+rows-1)/rows;
  assert(need==22 && shelf_scene_state.cells>=need);
  assert(shelf_scene_state.cw==(K*38<=ATLAS/cols?K*38:ATLAS/cols) && shelf_scene_state.cw>ATLAS/((ROOM_BOXES+2+rows-1)/rows));
  assert(ATLAS/((need+1)/2)>=38);   /* K = 1: two rows of 200 px, eleven columns of 46 px: room for 38 */
 }
 /* thin cases still ask for the whole draw bound */
 static shelf_box cases[300];for(int i=0;i<300;i++)cases[i].t=10.625f;
 shelf_scene_view->rows[0]=(shelf_row){300,cases,125,1.6f};
 assert(shelf_scene_cells_needed(&shelf_scene_view->rows[0])==ROOM_BOXES+2);
 puts("shelf spine cells: populated/empty Favorites, one-atlas thick-box capacity and full-size carton prints PASS");
}
''')
    exe = Path(td) / 'cells'
    subprocess.run([os.environ.get('CC', 'cc'), '-std=gnu11', '-Wall', '-Wextra',
                    '-Werror', '-fsanitize=undefined', '-fno-sanitize-recover=all',
                    '-I' + str(root / 'app/ui'), '-I' + str(root / 'include/breadbox'), str(p), str(root / 'app/ui/shelf_frame.c'),
                    '-lm', '-o', str(exe)], check=True)
    subprocess.run([str(exe)], check=True)
