// A cover lane keeps no pointer into a library row. The row is retired (its strings freed, new ones put in) while the
// lane is inside its job: the lane works on its own copy, and its result is matched by key, so a slot whose number now
// means another game gets nothing (ASan: any read of the freed row fails the test).
#define COVERS_THREADED
#include "sdk.h"
#include <stdatomic.h>
#include "implementation.h"
bool breadbox_import_pause(void){return true;}
void breadbox_import_resume(void){}
static bool cart_cover(int index,bb_cover_item *out) {assert(index==0 || index==1);*out=(bb_cover_item){.title=game.title,.code=game.group,.path=game.ndiscs?game.discs[0]:NULL};
 snprintf(out->made,sizeof(out->made),"%s",game.cover_key);out->key=out->made;   /* as gba_cover_item: the key lives in the item */
 return true;}
static const bb_system_t cart={.id="gba",.cover_item=cart_cover,.logo_url="https://test.invalid/logo.png"};
const bb_system_t *const bb_systems[]={&cart};
const unsigned bb_system_count=1;
bool bb_index_get(const bb_system_t *s,int i,char *p,size_t cap,bb_entry *e) {(void)s;(void)i;(void)p;(void)cap;(void)e;return false;}
const bb_system_t *bb_system_by_id(const char *id) {return !strcmp(id,"gba")?&cart:NULL;}
#define TEST_BASE 65536
static atomic_bool hold_load;
static atomic_uint entered;
static atomic_bool decoding_logo, finish_logo;
u32 *__wrap_covers_mark_decode(const char *path, int max, int *w, int *h)
{
 assert(strstr(path,"/logos/gba.png") && max==LOGO_MAX);
 atomic_store(&decoding_logo,true);
 while(!atomic_load(&finish_logo)) usleep(100);
 *w=2;*h=3;
 u32 *px=calloc(6,sizeof(*px));assert(px);px[5]=0x12345678;
 return px;
}
static void svcSleepThread(long long ns) { usleep(ns/1000); }
static void log_printf(const char *fmt,...)
{
 if (!strcmp(fmt,"covers: start #%d\n")) {
  atomic_fetch_add(&entered,1);
  while(atomic_load(&hold_load)) usleep(100);
 }
}
static void *run_worker(void *arg) { covers_worker_main(arg);return NULL; }
static void check_logo(void)
{
 int w=0,h=0;
 assert(!covers_logo(&cart,&w,&h));
 covers_resume();
 u64 deadline=osGetTime()+5000;
 while(!atomic_load(&decoding_logo)){assert(osGetTime()<deadline);usleep(100);}
 assert(covers_busy_workers==1 && covers_stop_pending());
 assert(!covers_logo(&cart,&w,&h));
 atomic_store(&finish_logo,true);
 deadline=osGetTime()+5000;
 const u32 *px=NULL;
 while(!(px=covers_logo(&cart,&w,&h))){assert(osGetTime()<deadline);usleep(100);}
 assert(w==2 && h==3 && px[5]==0x12345678);
 deadline=osGetTime()+5000;
 while(covers_stop_pending()){assert(osGetTime()<deadline);usleep(100);}
}

int main(void)
{
 covers_init();sw_nonet=true;
 covers_thumbs_loaded=covers_own_pngs_ok=true;
 pthread_t worker;assert(!pthread_create(&worker,NULL,run_worker,NULL));
 check_logo();
 for(int round=0;round<50;round++) {
  game.cover_key=strdup("old key");game.title=strdup("Old title");
  game.ndiscs=1;game.discs[0]=strdup("old disc.cue");
  atomic_store(&entered,0);atomic_store(&hold_load,true);
  covers_get(round%2 ? TEST_BASE : 0,NULL);covers_resume();
  u64 deadline=osGetTime()+5000;
  while(atomic_load(&entered)<1) {assert(osGetTime()<deadline);usleep(100);}
  // the lane is inside its job (claimed, "start" logged): the row is retired under it, with no drain
  covers_lock();   // (a row's owner changes it under the list lock here, so TSan sees only the lane's own reads)
  free(game.cover_key);free(game.title);free(game.discs[0]);
  game.cover_key=strdup("new key");game.title=strdup("New title");game.discs[0]=strdup("new disc.cue");
  LightLock_Unlock(&covers_list_lock);
  atomic_store(&hold_load,false);
  deadline=osGetTime()+5000;
  while(covers_busy_workers) {assert(osGetTime()<deadline);usleep(100);}
  covers_lock();
  // the slot's number now means another game: the old result is dropped, the slot is free, nothing of the old row is kept
  assert(covers_slots[0].game==-1 && covers_slots[0].state==0 && !covers_slots[0].pixels);
  LightLock_Unlock(&covers_list_lock);
  deadline=osGetTime()+5000;
  while(covers_stop_pending()) {assert(osGetTime()<deadline);usleep(100);}   // the lane is out of every job (the idle small-copy work too)
  free(game.cover_key);free(game.title);free(game.discs[0]);memset(&game,0,sizeof(game));
 }
 covers_quit=true;covers_paused=false;
 assert(!pthread_join(worker,NULL));
 covers_exit();
 puts("PASS a lane works on a copy of its game and its result is matched by key: the row retired under it is never read");
}

bool bb_update_installing(void){return false;}
bool bb_update_committed(void){return false;}
bool bb_update_net_busy(void){return false;}
bool bb_update_net_stop(void){return true;}
