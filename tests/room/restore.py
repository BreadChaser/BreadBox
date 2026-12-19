#!/usr/bin/env python3
"""Execute the kept-box handoff: queued reads, colours by game identity (also into a library published again during
the game), owned publication and cancellation."""
from pathlib import Path
import subprocess,tempfile
root=Path(__file__).resolve().parents[2]
s=(root/'app/ui/shelf.c').read_text()
colors=(root/'app/ui/shelf_colors.c').read_text()
code=colors[colors.index('// Box colours by game identity'):]
e=s.index("static void ensure_built(void)");code+=s[e:s.index("static int preload_step",e)]
prefix=r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define BB_MENU_CODE
#define BB_LATE_BSS
#define MAX_BOXES 16
typedef uint64_t u64;typedef uint32_t u32;typedef struct bb_system bb_system_t;
static inline uint64_t covers_name_hash(const char *s){uint64_t h=1469598103934665603ull;for(;*s;s++)h=(h^(uint8_t)*s)*1099511628211ull;return h;}
static unsigned covers_thumbs_made(void){return 0;}
#define SYSCLOCK_ARM11 1000000ull
static u64 ticks=1;
static u64 svcGetSystemTick(void){return ticks;}
typedef struct {char title[32];char key[16];u32 color,accent;bool nocover,logo;const bb_system_t *system;int row;bool fav;unsigned last,seconds;int spine;} shelf_box;
#define S1 ((const bb_system_t *)1)
#define S2 ((const bb_system_t *)2)
static shelf_box *boxes;
static int nboxes;static unsigned generation;static bool built;
typedef struct {int n;} shelf_row;
typedef struct {int nrows;unsigned layout;shelf_row *rows;} shelf_view;
static shelf_view view={.nrows=2};
void shelf_colors_release(void);
typedef struct {const bb_system_t *system;u64 key;u32 color,accent;bool nocover,logo,old;} box_color;
static bool worker,cancelled,unavailable,complete;
static unsigned key=9;
static unsigned library_key(void){return key;}
static bool bb_index_complete(void){return complete;}
static void first_view(void){}
void shelf_colors_apply(shelf_box *b,int n);
static int builds;
// the live catalog: one game ("a"), its colour unknown until the shelf applies what it knows (as build() does)
static void build(void){builds++;nboxes=1;strcpy(boxes[0].key,"a");boxes[0].color=boxes[0].accent=0;boxes[0].system=S1;boxes[0].row=5;shelf_colors_apply(boxes,nboxes);generation=key;}
static void (*queued)(void *);static void *queued_arg;
static bool bb_index_cancelled(void){assert(worker);return cancelled;}
static bool bb_index_defer_visible(void (*fn)(void *),void *arg){assert(!worker && !queued);if(unavailable)return false;queued=fn;queued_arg=arg;return true;}
static bool shelf_color_cache_take(box_color **out,int *count){assert(!worker);*out=NULL;*count=0;return false;}
static box_color *shelf_color_cache_read(int *count){
 assert(worker);
 box_color *read=malloc(3*sizeof(*read));assert(read);
 read[0]=(box_color){.system=S1,.key=covers_name_hash("a"),.color=11,.accent=111};
 read[1]=(box_color){.system=S1,.key=covers_name_hash("b"),.color=22};
 read[2]=(box_color){.system=S2,.key=covers_name_hash("c"),.color=33};
 *count=3;return read;
}
static bool shelf_box_color_entry(const shelf_box *box,box_color *color){
 (void)box;(void)color;assert(false);return false;  /* the mock build only applies known colours */
}
static bool shelf_color_cache_capture(const shelf_box *box,int n){(void)box;(void)n;return false;}
static void shelf_color_cache_queue(box_color *v,int n,bool settled){(void)v;(void)n;(void)settled;}
static void log_printf(const char *fmt,...){(void)fmt;}
static void run(void){assert(queued);worker=true;queued(queued_arg);queued=NULL;worker=false;}
'''
main=r'''
int main(void){
 kept.saved=true;kept.nrows=2;kept.generation=9;
 unavailable=true;
 for(int frame=0;frame<3;frame++){
  for(int call=0;call<120;call++){ensure_built();assert(boxes && built);}
  assert(restore.failures==(unsigned)frame+1);ticks+=100000;
 }
 assert(!kept.saved && restore.failures==3 && !queued);
 unavailable=false;kept.saved=true;
 ensure_built();assert(queued && boxes);
 for(int i=0;i<120;i++){ensure_built();assert(boxes && !shelf_colors_ready(built));}   /* a covered return waits for the read */
 run();assert(restore.data);
 // The player changes metadata while the worker is pending; the library is published again during the game (key 8).
 boxes[0].fav=true;boxes[0].last=999;boxes[0].seconds=1234;boxes[0].spine=9;
 shelf_box *live=boxes;unsigned layout=view.layout;
 key=8;ensure_built();
 assert(!restore.data && shelf_colors_ready(built));   /* read and let go at once */
 assert(boxes==live && view.layout==layout && boxes[0].color==11 && boxes[0].accent==111);   /* by identity: its row moved */
 assert(boxes[0].fav && boxes[0].last==999 && boxes[0].seconds==1234 && boxes[0].spine==9);
 // a rebuild keeps them (build() applies what the shelf knows)
 int b0=builds;key=9;ensure_built();ensure_built();assert(builds>b0 && boxes[0].color==11 && generation==9 && nboxes==1);
 assert(!kept.saved && !restore.data);
 // A live colour wins over the kept one.
 kept.saved=true;boxes[0].color=77;ensure_built();run();ensure_built();ensure_built();assert(boxes[0].color==77 && !kept.saved);
 kept.saved=true;cancelled=true;ensure_built();run();ensure_built();assert(!kept.saved && boxes);
 // A rescan (Hold Y) while a kept-box read is in flight: what it reads is from before the rescan, and is dropped.
 cancelled=false;kept.saved=true;ensure_built();shelf_colors_forget(&view, boxes, nboxes);run();ensure_built();ensure_built();
 assert(boxes[0].color==0 && !restore.data && !restore.discard && !kept.saved);
 // Same generation, incompatible row count on a complete index: drop, never retain forever.
 cancelled=false;kept.saved=true;kept.nrows=1;complete=true;key=9;
 ensure_built();run();ensure_built();assert(!kept.saved && !restore.data && boxes);
 free(boxes);free(colors.v);
 return 0;
}
'''
with tempfile.TemporaryDirectory() as td:
 p=Path(td);(p/'test.c').write_text(prefix+code+main)
 subprocess.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-Wno-unused-function','-fsanitize=address,undefined',str(p/'test.c'),'-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test')],cwd=td,check=True)
print('Kept boxes (live metadata/geometry preserved, no relayout): colours by identity before the reveal, also after a republish, bounded retries, cancellation and stale catalog PASS')
