/* Read the card's postcard inventory on the index worker. No renderer or transient overlay is held. */
#include "bb_postcard_inventory.h"
#include "bb_progress_owner.h"
#include "question_text.h"
#include "bb_slots.h"
#include <string.h>

enum { QUEUED, RUNNING, CANCELING, READY, DISCARDED, ABANDONED };

static int read_state(const bb_postcard_inventory *r)
{
 return __atomic_load_n(&r->state,__ATOMIC_ACQUIRE);
}

static bool canceled(void *arg)
{
 return read_state(arg)==CANCELING;
}

#if R15_SAVE_SLOTS
static bool slot_records_absent(const bb_postcard_inventory_io *io,const char *folder)
{
 static const char *const records[]={BBP_SLOT_MANIFEST_NAME,BBP_SLOT_MANAGED};
 for(unsigned i=0;i<sizeof(records)/sizeof(*records);i++) {
  char path[512];
  int n=io->format(path,sizeof(path),"%s/%s",folder,records[i]);
  if(n<0 || n>=(int)sizeof(path) || !io->absent(path))return false;
 }
 return true;
}

static int folder_base(const bbg_game *owner,const bbp_game *game,void *arg)
{
 (void)owner;
 bb_postcard_inventory *r=arg;
 const bb_postcard_inventory_io *io=r->io;
 bb_slot_manifest m;
 unsigned number=r->slot;
 uint32_t generation=BBP_INITIAL_GENERATION;
 if(io->slots(game->progress_dir,&m)) {
  if(!number)number=bb_slot_active(&m);
  if(number<1 || number>BBP_PLAYTHROUGH_COUNT)return -1;
  generation=m.slot[number-1].generation;
 } else {
  if(number>1 || !slot_records_absent(io,game->progress_dir))return -1;
  number=1;
 }
 if(!generation || strlen(game->progress_dir)>=sizeof(r->pick.folder))return -1;
 const bbp_playthrough playthrough={game,number,generation};
 int n=io->playthrough_path(r->base,sizeof(r->base),BBP_STATE_BASE,&playthrough,0,NULL);
 if(n<0 || n>=(int)sizeof(r->base))return -1;
 strcpy(r->pick.folder,game->progress_dir);
 r->pick.number=number;
 r->pick.generation=generation;
 return 1;
}
#endif

static bool loose_base(bb_postcard_inventory *r)
{
 const bb_postcard_inventory_io *io=r->io;
 char name[512];
 bbp_game game={.system=r->system->id,.key=name};
 if(r->pick.ps1) {
  const bb_legacy_continue_ops *legacy=r->system->shell->legacy_continue;
  if(!legacy->card_lookup || !legacy->card_lookup(r->pick.path,name,sizeof(name),NULL,NULL))return false;
  game.system=NULL;
 } else {
  bb_content_id id={0};
  /* GBA's launch preflight returns a provisional key when asked for an error message. */
  if(!r->system->identify || !r->system->identify(r->pick.path,NULL,&id,NULL,0))return false;
  strcpy(name,id.key);
 }
 int n=io->path(r->base,sizeof(r->base),BBP_STATE_BASE,&game,0,NULL);
 return n>=0 && n<(int)sizeof(r->base);
}

static void scan(bb_postcard_inventory *r)
{
 const bb_postcard_inventory_io *io=r->io;
 int found=0;
 unsigned present=0;
 r->retry_after=0;
#if R15_SAVE_SLOTS
 if(r->system->shell && r->system->shell->earlier_saves)
  found=io->peek(bb_card_earlier(r->system->shell),r->pick.path,folder_base,r,true);
 if(found==BBP_EARLIER_BUSY && r->retries<BB_POSTCARD_BUSY_RETRIES) {
  r->retries++;
  r->retry_after=io->clock()+io->retry_delay;
 }
#endif
 bool known=found>=0;
 if(!canceled(r) && known && (found || (r->slot<=1 && loose_base(r)))) {
#if R15_SAVE_SLOTS
  r->pick.loose_upgrade=!found && r->pick.ps1;
#endif
  uint32_t names,recovery;
  bool listed=(!r->pick.ps1 || r->pick.folder[0]) && io->list(r->base,&names,&recovery);
  for(int card=0;card<BB_SLOTS && !canceled(r);card++) {
   if(listed) {
    if(names&(1u<<bb_slot_file(card)))present|=1u<<card;
    continue;
   }
   char path[512];
   int n=r->pick.ps1 && !r->pick.folder[0] ?
    io->format(path,sizeof(path),"%s" BBP_LOOSE_STATE_EXT_FMT,r->base,card) :
    io->state_path(path,sizeof(path),r->base,(unsigned)bb_slot_file(card),"");
   unsigned copies;
   safe_name_t name=n>=0 && n<(int)sizeof(path)?io->candidates(path,&copies):SAFE_NAME_UNREADABLE;
   if(name==SAFE_NAME_PRESENT)present|=1u<<card;
   if(name==SAFE_NAME_UNREADABLE)known=false;
  }
 } else if(r->slot<=1)known=false;
 r->present=present;
 r->known=known || present;
}

void mod_postcard_inventory_read(void *arg)
{
 bb_postcard_inventory *r=arg;
 int state=QUEUED;
 if(!__atomic_compare_exchange_n(&r->state,&state,RUNNING,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) {
  /* The menu abandoned this queued job and handed its allocation to us. */
  r->io->release(r);
  return;
 }
 r->io->read_cancel(canceled,r);
 scan(r);
 r->io->read_cancel(NULL,NULL);
 state=RUNNING;
 if(!__atomic_compare_exchange_n(&r->state,&state,READY,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED))
  __atomic_store_n(&r->state,DISCARDED,__ATOMIC_RELEASE);
}

static bool same_card(const bb_postcard_inventory *r,const bb_system_t *system,const char *key,unsigned slot)
{
 return r && r->system==system && r->slot==slot && !strcmp(r->key,key);
}

/* Cancel an unclaimed job without waiting for the index queue. A claimed job
 * keeps the menu's reference until it has left the owner route and published
 * its acknowledgment. Only the menu calls leave and update. */
bool mod_postcard_inventory_leave(bb_postcard_inventory **current)
{
 bb_postcard_inventory *r=*current;
 if(!r)return true;
 int state=read_state(r);
 if(state==QUEUED && __atomic_compare_exchange_n(&r->state,&state,ABANDONED,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) {
  *current=NULL;
  return true;
 }
 if(state==RUNNING && __atomic_compare_exchange_n(&r->state,&state,CANCELING,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))
  return false;
 if(state==CANCELING)return false;
 r->io->release(r);
 *current=NULL;
 return true;
}

const bb_postcard_inventory *mod_postcard_inventory_result(const bb_postcard_inventory *r,
 const bb_system_t *system,const char *key,unsigned slot)
{
 return same_card(r,system,key,slot) && read_state(r)==READY && r->known ? r : NULL;
}

const bb_postcard_inventory *mod_postcard_inventory_update(bb_postcard_inventory **current,
 const bb_postcard_inventory_io *io,const bb_system_t *system,const char *key,unsigned slot,const void *game)
{
 if(!system)return NULL;
 if(!same_card(*current,system,key,slot) || read_state(*current)==DISCARDED)
  if(!mod_postcard_inventory_leave(current))return NULL;
 bb_postcard_inventory *r=*current;
 if(r) {
  if(read_state(r)!=READY)return NULL;
  if(!r->retry_after)return r;
  if(io->clock()<r->retry_after)return NULL;
 } else {
  const bb_legacy_continue_ops *legacy=system->shell?system->shell->legacy_continue:NULL;
  bool ps1=legacy && legacy->postcard_preview;
  bb_catalog_item item;
  if((!ps1 && !system->save) || io->resolve(game,&item)<0)return NULL;
  r=io->allocate(1,sizeof(*r));
  if(!r)return NULL;
  *current=r;
  r->system=system;
  r->slot=slot;
  r->io=io;
  strcpy(r->key,key);
  strcpy(r->pick.path,item.path);
  r->pick.ps1=ps1;
 }
 r->state=QUEUED;
 if(!io->defer(mod_postcard_inventory_read,r)) {
  /* No worker accepted the request. Retry scheduling at the regular interval. */
  r->state=READY;
  r->retry_after=io->clock()+io->retry_delay;
 }
 return NULL;
}
