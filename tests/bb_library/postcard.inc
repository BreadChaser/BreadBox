#include <pthread.h>
#include "../../modules/resident/parts/23_postcard_inventory.h"
#include "../../modules/resident/parts/23_postcard_inventory_runtime.inc"

static bb_postcard_inventory *shelf_read;
static const bb_postcard_inventory_api *inventory_api(void){return &postcard_inventory_api;}
static bool picker_open;
#if BB_PS1_FOLDERS
bool bb_save_slots_stop_look(void){return true;}
#endif
#include "stop-postcards.inc"

static pthread_t reader;
static pthread_barrier_t lookup;
static char disc_name[PATH_LEN];

static void meet_lookup(void)
{
 int r=pthread_barrier_wait(&lookup);
 assert(r==0 || r==PTHREAD_BARRIER_SERIAL_THREAD);
}

static bool read_postcard_key(const char *path,char *out,size_t cap,const char *key,unsigned seen[2])
{
 assert(!key && !seen);
 (void)path;(void)out;(void)cap;
 const game_t *row=library_get(library_count()-1);
 assert(row && row->ndiscs>0);
 const char *disc=row->discs[0];
 snprintf(disc_name,sizeof disc_name,"%s",disc);
 meet_lookup();   /* the menu attempts to replace the list while this pointer is borrowed */
 meet_lookup();
 assert(!strcmp(disc,disc_name) && safe_read_cancelled(NULL));
 return false;
}

static bool preview_postcard(const char *base,int card,char *path,size_t cap,
 struct bb_slot_info *info,struct bb_numbered_state_token *token,uint16_t *pixels)
{
 (void)base;(void)card;(void)path;(void)cap;(void)info;(void)token;(void)pixels;
 assert(0);return false;
}

typedef struct {void (*work)(void *);void *arg;} lookup_job;
static lookup_job job;
static void *run_lookup(void *arg)
{
 lookup_job *run=arg;
 run->work(run->arg);
 return NULL;
}

static bool defer_lookup(void (*work)(void *),void *arg)
{
 job=(lookup_job){work,arg};
 return pthread_create(&reader,NULL,run_lookup,&job)==0;
}

static int resolve_postcard(const void *game,bb_catalog_item *item)
{
 (void)game;
 strcpy(item->path,"sdmc:/games/card.cue");
 return 0;
}

static void begin_postcard_lookup(void)
{
 static const bb_legacy_continue_ops legacy={.card_lookup=read_postcard_key,.postcard_preview=preview_postcard};
 static const bb_shell_ops shell={.legacy_continue=&legacy};
 static const bb_system_t system={.id="ps1",.shell=&shell};
 static const bb_postcard_inventory_io io={
  .allocate=calloc,.release=free,.defer=defer_lookup,.resolve=resolve_postcard,.read_cancel=safe_set_read_cancel,
 };
 assert(!pthread_barrier_init(&lookup,NULL,2));
 assert(!inventory_api()->update(&shelf_read,&io,&system,"card",0,NULL));
 meet_lookup();
}

static void finish_postcard_lookup(void)
{
 meet_lookup();
 assert(!pthread_join(reader,NULL));
 assert(bb_card_postcards_stop_ps1() && !shelf_read);
 assert(!pthread_barrier_destroy(&lookup));
}
