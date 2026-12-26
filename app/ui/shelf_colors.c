#include "shelf_colors.h"

#include <stdlib.h>
#include "app_log.h"
#include "cold_code.h"
#include "covers.h"
#include "covers_match.h"
#include "shelf_color_cache.h"
#include "shelf_workers.h"

// Box colours by game identity (system + key). Learnt from the small covers a box a frame, they are kept across
// rebuilds (a library publication makes the boxes again) and come back from the kept boxes after a game, also when
// the library was published again meanwhile.
static struct { box_color *v; int n; unsigned thumbs_made; } colors BB_LATE_BSS;
static BB_MENU_CODE int color_cmp(const void *a, const void *b)
{
 const box_color *x=a,*y=b;
 if(x->system!=y->system)return (uintptr_t)x->system<(uintptr_t)y->system?-1:1;
 return x->key<y->key?-1:x->key>y->key;
}
// One game's entries in order of trust: a colour before "no cover", then the newer one.
static BB_MENU_CODE int color_rank_cmp(const void *a, const void *b)
{
 const box_color *x=a,*y=b;
 int c=color_cmp(a,b);
 return c?c:(x->color==0)!=(y->color==0)?(x->color==0)-(y->color==0):x->old-y->old;
}
// A box's entry, if it knows anything (a colour, "no cover", a logo on the card).
// Known entries (n of them, from boxes or the kept file) join the table: they replace older entries of the same game.
static BB_MENU_CODE void colors_join(const box_color *add, int n)
{
 box_color *v=n?malloc((size_t)(colors.n+n)*sizeof(*v)):NULL;
 if(!v)return;
 int m=0;
 for(int i=0;i<n;i++)v[m++]=add[i];
 for(int i=0;i<colors.n;i++){v[m]=colors.v[i];v[m++].old=true;}
 qsort(v,m,sizeof(*v),color_rank_cmp);
 int k=0;
 for(int i=0;i<m;i++)if(!k || color_cmp(&v[k-1],&v[i]))v[k++]=v[i];
  else v[k-1].logo|=v[i].logo;   // a game's logo seen on the card in any of its entries stays known
 for(int i=0;i<k;i++)v[i].old=false;
 free(colors.v);colors.v=v;colors.n=k;
}
BB_MENU_CODE void shelf_colors_remember(const shelf_box *b, int n)
{
 int known=0;
 box_color e;
 for(int i=0;i<n;i++)known+=shelf_box_color_entry(&b[i],&e);
 box_color *add=known?malloc((size_t)known*sizeof(*add)):NULL;
 if(!add)return;
 int m=0;
 for(int i=0;i<n;i++)if(shelf_box_color_entry(&b[i],&add[m]))m++;
 colors_join(add,m);
 free(add);
}
// A small cover was made (downloaded or filled), maybe for a box off screen: "no cover" is no longer known.
BB_MENU_CODE void shelf_colors_covers_changed(shelf_box *boxes, int nboxes)
{
 unsigned made=covers_thumbs_made();
 if(made==colors.thumbs_made)return;
 colors.thumbs_made=made;
 for(int i=0;i<nboxes;i++)boxes[i].nocover=false;
 int k=0;
 for(int i=0;i<colors.n;i++)if(colors.v[i].color || colors.v[i].logo){   // a logo on the card stays known
  colors.v[k]=colors.v[i];
  if(!colors.v[k].color)colors.v[k].nocover=false;
  k++;
 }
 colors.n=k;
}
BB_MENU_CODE void shelf_colors_apply(shelf_box *b, int n)
{
 for(int i=0;i<n && colors.n;i++) {
  if(!b[i].key[0])continue;
  box_color q={b[i].system,covers_name_hash(b[i].key),0,0,false,false,false};
  const box_color *c=bsearch(&q,colors.v,colors.n,sizeof(q),color_cmp);
  if(!c)continue;
  b[i].logo|=c->logo;
  if(b[i].color && b[i].accent)continue;
  if(!b[i].color)b[i].color=c->color;
  if(!b[i].accent)b[i].accent=c->accent;
  if(!b[i].color)b[i].nocover=c->nocover;
 }
}

// Keep only the colours we know; the live catalog owns the boxes and their layout.
static struct { bool saved; int nboxes, nrows; unsigned generation; u64 games; } kept BB_LATE_BSS;
static bool capture_colors BB_LATE_BSS, save_colors BB_LATE_BSS, settled_colors BB_LATE_BSS;
// The shelf's games in order (system and identity of every box): equal means the same shelf, whatever the library's
// publication count says (the index publishes the same games again after a game). Refresh on keep too: Favorites can change without moving the system shelves.
static BB_MENU_CODE u64 boxes_games(const shelf_view *view, const shelf_box *boxes, int nboxes, bool refresh)
{
 static unsigned layout BB_LATE_BSS;
 static u64 games BB_LATE_BSS;
 static bool known BB_LATE_BSS;
 if(!refresh && known && layout==view->layout)return games;
 u64 h=1469598103934665603ull;
 for(int i=0;i<nboxes;i++)h=(h^(covers_name_hash(boxes[i].key)+(u64)(uintptr_t)boxes[i].system))*1099511628211ull;
 for(int r=0;r<view->nrows;r++)h=(h^(u64)view->rows[r].n)*1099511628211ull;
 layout=view->layout;games=h;known=true;
 return h;
}
BB_MENU_CODE void shelf_colors_keep(const shelf_view *view, shelf_box *boxes, int nboxes, bool built, unsigned generation)
{
 kept.saved = boxes && built && nboxes;
 kept.nrows = kept.saved ? view->nrows : 0;
 kept.nboxes = nboxes;
 kept.generation = generation;
 kept.games = kept.saved ? boxes_games(view, boxes, nboxes, true) : 0;
 bb_shelf_colors_kept_save(kept.saved, kept.nboxes, kept.nrows, kept.generation, kept.games);
 if (kept.saved) shelf_colors_covers_changed(boxes, nboxes);
 save_colors = shelf_color_cache_capture(boxes, kept.saved ? nboxes : 0) && capture_colors;
 capture_colors = false;
}

// Owned worker snapshot lives in app (shelf_home_stub.c); only the main thread installs it into the shelf.
static struct { bool read, discard; unsigned failures; u64 retry_at; } restore BB_LATE_BSS;
static int restore_done BB_LATE_BSS;
static int restore_n BB_LATE_BSS;
static box_color *restore_data BB_LATE_BSS;
static BB_MENU_CODE void restore_poll(void)
{
 if (restore_done != 1) return;
 void *data = NULL;
 int n = 0;
 int st = bb_shelf_colors_restore_poll(&data, &n);
 if (st == 2) {
  restore_data = (box_color *)data;
  restore_n = n;
  restore_done = 2;
 }
}
BB_MENU_CODE void shelf_colors_state_restore(void)
{
 bb_shelf_colors_kept_load(&kept.saved, &kept.nboxes, &kept.nrows, &kept.generation, &kept.games);
}
BB_MENU_CODE void shelf_restore_request(void)
{
 restore_poll();
 if (!kept.saved || restore_done) return;
 if (shelf_color_cache_take(&restore_data, &restore_n)) {
  restore_done = 2;
  return;
 }
 save_colors = false;
 if (restore.discard) { kept.saved = false; return; }
 u64 now = svcGetSystemTick();
 if (restore.retry_at && now < restore.retry_at) return;
 restore_done = 1;
 if (!bb_shelf_colors_defer_restore()) {
  restore_done = 0;
  restore.retry_at = now + SYSCLOCK_ARM11 / 10;
  if (++restore.failures >= 3) kept.saved = false;
 } else { restore.failures = 0; restore.retry_at = 0; restore.read = false; }
}
BB_MENU_CODE bool shelf_colors_restore(const shelf_view *view, shelf_box *boxes, int nboxes, bool built, unsigned generation)
{
 restore_poll();
 if (!kept.saved && !restore_done) return false;
 shelf_restore_request();
 if(restore_done!=2)return false;
 if(restore.discard){free(restore_data);restore_data=NULL;restore.discard=false;restore_done=0;return false;}
 // Their colours at once, by identity, also into a library published again meanwhile (build() keeps them);
 // the live catalog owns geometry, favorites, history and navigation.
 bool data=restore_data!=NULL;
 if(data){colors_join(restore_data,restore_n);free(restore_data);restore_data=NULL;}
 restore.read|=data;
 if(built && boxes)shelf_colors_apply(boxes,nboxes);
 bool match=kept.saved && kept.nrows==view->nrows && library_key()==kept.generation;
 if(!match && kept.saved && !bb_index_complete())return false;
 if(match && restore.read && (!built || generation!=library_key()))return false;
 bool adopted=restore.read && match;
 restore.read=false;
 restore_done=0;
 kept.saved=false;
 if(adopted)log_printf("shelf: %d kept boxes published from worker (colors only, no relayout)\n",nboxes);
 return adopted;
}
// A rescan (Y): colours learnt again from the covers (they may have changed), cells made again with the next layout.
BB_MENU_CODE void shelf_colors_forget(shelf_view *view, shelf_box *boxes, int nboxes)
{
 shelf_colors_release();
 for(int i=0;i<nboxes;i++){boxes[i].color=boxes[i].accent=0;boxes[i].nocover=boxes[i].logo=false;}
 save_colors=false;kept.saved=restore.read=false;restore.discard=restore_done!=0;   // a kept-box read from before it is dropped
 view->layout++;
}
// Reveal the covered return once its kept colors are ready.
BB_MENU_CODE bool shelf_colors_ready(bool built)
{
 restore_poll();
 return !kept.saved || restore.read || (restore_done==2 && !restore_data && built);
}

BB_MENU_CODE bool shelf_colors_catalog_matches(const shelf_view *view, const shelf_box *boxes, int nboxes, unsigned generation)
{
 return kept.nrows && kept.nrows == view->nrows && kept.nboxes == nboxes && generation == library_key() &&
        boxes_games(view, boxes, nboxes, false) == kept.games;
}

BB_MENU_CODE void shelf_colors_prepare_capture(bool capture, bool settled)
{
 capture_colors = capture;
 settled_colors = settled;
}

BB_MENU_CODE void shelf_colors_cancel_restore(void)
{
 // Index shutdown drains deferred jobs before the menu releases memory.
 bb_shelf_colors_restore_cancel();
 free(restore_data);
 restore_data = NULL;
 restore.read = restore.discard = false;
 restore_done = 0;
 restore.failures = 0;
 restore.retry_at = 0;
}

BB_MENU_CODE void shelf_colors_release(void)
{
 free(colors.v);
 colors.v = NULL;
 colors.n = 0;
}

BB_MENU_CODE void shelf_colors_queue_save(void)
{
 if (!save_colors) return;
 save_colors = false;
 // The v1 disk cache is optional. Keep all colours live and write a compatible subset.
 shelf_color_cache_queue(colors.v, colors.n < SHELF_CACHE_MAX ? colors.n : SHELF_CACHE_MAX, settled_colors);
}
