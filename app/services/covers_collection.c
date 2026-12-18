/* GPL-2.0-or-later. Plan distinct cover keys from a settled library, in small
 * worker steps under the same lock as shelf claims. A foreground slot or a
 * cover offered by the shelf keeps its existing priority over this fill. */
#include "covers_internal.h"
#include "cold_code.h"
BB_MENU_OBJECT;

enum { UNSETTLED, READY, MISSING, UNVERIFIED };
typedef struct { u64 key; int game; unsigned state; } collection_entry;
typedef struct {
 collection_entry *entries;
 unsigned count, cap, cursor, system, index;
 bool planned, settled_logged;
 bb_cover_totals totals;
} collection_plan;

static BB_MENU_CODE void log_settled(collection_plan *p)
{
 if(!p || !p->planned || p->settled_logged)return;
 if(p->totals.ready+p->totals.missing+p->totals.unverified<p->totals.total)return;
 p->settled_logged=true;
 static const char fmt[] BB_MENU_TEXT_CONST="covers: all settled total=%u ready=%u missing=%u unverified=%u\n";
 log_printf(fmt,p->totals.total,p->totals.ready,p->totals.missing,p->totals.unverified);
}

static collection_plan *plan(void){return covers_core->collection_art;}

void covers_collection_clear(void)
{
 __atomic_store_n(&covers_core->collection_enabled,false,__ATOMIC_RELEASE);
 collection_plan *p=plan();
 if(!p)return;
 free(p->entries);
 free(p);
 covers_core->collection_art=NULL;
}

BB_MENU_CODE void covers_collection_start(void)
{
 if(!covers_core || sw_nocovers || __atomic_load_n(&covers_core->collection_enabled,__ATOMIC_ACQUIRE) || bb_index_busy())return;
 for(unsigned i=0;i<bb_system_count;i++){
  const bb_shell_ops *ops=bb_systems[i]->shell;
  if(ops && ops->library_final && !ops->library_final())return;
 }
 if(LightLock_TryLock(&covers_list_lock))return;
 if(!fill){int empty=0;covers_hint_set(&empty,0);}
 if(!__atomic_load_n(&covers_core->collection_enabled,__ATOMIC_RELAXED)){
  __atomic_store_n(&covers_core->collection_enabled,true,__ATOMIC_RELEASE);
  LightEvent_Signal(&covers_wake);
 }
 LightLock_Unlock(&covers_list_lock);
}

BB_MENU_CODE bool covers_collection_progress(bb_cover_totals *out)
{
 if(!covers_core){*out=(bb_cover_totals){0};return true;}
 if(LightLock_TryLock(&covers_list_lock))return false;
 collection_plan *p=plan();
 *out=p?p->totals:(bb_cover_totals){0};
 out->planned=p && p->planned;
 out->offline=sw_nonet || __atomic_load_n(&covers_core->offline_now,__ATOMIC_RELAXED);
 LightLock_Unlock(&covers_list_lock);
 return true;
}

static unsigned lower_bound(const collection_plan *p,u64 key)
{
 unsigned lo=0,hi=p->count;
 while(lo<hi){
  unsigned m=lo+(hi-lo)/2;
  if(p->entries[m].key<key)lo=m+1;else hi=m;
 }
 return lo;
}

static void settled(collection_plan *p,collection_entry *e,unsigned status)
{
 if(e->state==status || (e->state==READY && status!=READY))return;
 if(e->state==MISSING)p->totals.missing--;
 if(e->state==UNVERIFIED)p->totals.unverified--;
 e->state=status;
 if(status==READY)p->totals.ready++;
 if(status==MISSING)p->totals.missing++;
 if(status==UNVERIFIED)p->totals.unverified++;
}

static bool offer(collection_plan *p,int game)
{
 u64 key;
 if(!covers_key_hash(game,&key))return true;
 unsigned i=lower_bound(p,key);
 if(i<p->count && p->entries[i].key==key)return true;
 if(p->count==p->cap){
  unsigned cap=p->cap?p->cap*2:128;
  collection_entry *entries=realloc(p->entries,cap*sizeof(*entries));
  if(!entries)return false;
  p->entries=entries;p->cap=cap;
 }
 memmove(p->entries+i+1,p->entries+i,(p->count-i)*sizeof(*p->entries));
 p->entries[i]=(collection_entry){.key=key,.game=game};
 p->count++;
 if(covers_thumb_find(key)>=0)settled(p,&p->entries[i],READY);
 return true;
}

static int plan_slice(collection_plan *p)
{
 for(unsigned work=0;work<8 && p->system<bb_system_count;work++){
  const bb_system_t *system=bb_systems[p->system];
  bool legacy=system->spine_art && system->spine_art->library_rows;
  int count=legacy?library_count():system->shell && system->shell->count?system->shell->count():bb_index_count(system);
 if(count<=0 || p->index>=(unsigned)count){p->system++;p->index=0;continue;}
  int id=legacy?(int)p->index:((int)p->system+1)*65536+(int)p->index;
  if(!offer(p,id))return -1;
  p->index++;
 }
 if(p->system<bb_system_count)return -2;
 p->totals.total=p->count;
 p->planned=true;
 log_settled(p);
 return 0;
}

BB_MENU_CODE int covers_collection_pick(int lane,cover_record *record)
{
 if(!__atomic_load_n(&covers_core->collection_enabled,__ATOMIC_ACQUIRE))return -1;
 collection_plan *p=plan();
 if(!p){
  p=calloc(1,sizeof(*p));
  if(!p)return -1;
  covers_core->collection_art=p;
 }
 if(!p->planned){int step=plan_slice(p);if(step)return step;}
 if(sw_nonet || osGetTime()<__atomic_load_n(&covers_net_retry_at,__ATOMIC_RELAXED))return -1;
 for(unsigned work=0;work<32 && p->cursor<p->count;work++){
  collection_entry *e=&p->entries[p->cursor++];
  if(e->state!=UNSETTLED || covers_inflight_has(e->key))continue;
  if(covers_thumb_find(e->key)>=0){settled(p,e,READY);continue;}
  if(!cover_game(e->game,record) || covers_name_hash(record->game.cover_key)!=e->key){settled(p,e,UNVERIFIED);continue;}
  covers_core->inflight[lane]=e->key;
  return e->game;
 }
 return p->cursor<p->count?-2:-1;
}

BB_MENU_CODE void covers_collection_finish(u64 key,bool ready,bool retry,bool confirmed_miss)
{
 collection_plan *p=plan();
 if(!p || !key)return;
 unsigned i=lower_bound(p,key);
 if(i>=p->count || p->entries[i].key!=key)return;
 if(ready)settled(p,&p->entries[i],READY);
 else if(confirmed_miss)settled(p,&p->entries[i],MISSING);
 else if(!retry)settled(p,&p->entries[i],UNVERIFIED);
 else if(p->entries[i].state==UNSETTLED && p->cursor>i)p->cursor=i;
 log_settled(p);
}
