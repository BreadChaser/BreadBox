/* Shelf controller for the shared postcard board. The overlay waits for its
 * reader before returning, so its code remains mapped until the last read. */
#include "postcard_picker_overlay.h"
#include "bb_state_disk.h"
#include "bb_point_reader.h"
#include <string.h>
#include "page_turn.h"
#include "question_text.h"

static const bb_postcard_picker_imports *io;

typedef struct {
 pc_fill_job job;
 const bb_postcard_inventory *inventory;
 bb_slot_info info;
 uint16_t *pixels;
 bb_postcard_launch choice;
} board_read;

/* The save service applies the full CRC and owner check before using the
 * selected token. The board needs only its header and matching sidecars. */
static void shared_preview(const char *path,const char *magic,bb_slot_info *info,uint16_t *pixels)
{
 unsigned present;
 if(io->candidates(path,&present)!=SAFE_NAME_PRESENT)return;
 char candidate[SAFE_PATH_CAP];
 bb_state_header h;
 for(safe_source_t from=SAFE_CURRENT;from<=SAFE_TEMP;from++) {
  if(!(present&(1u<<from)) || !io->candidate_path(candidate,path,from))continue;
  FILE *f=io->open(candidate,"rb");
  if(!f)continue;
  long size=io->seek(f,0,SEEK_END)==0 ? io->tell(f) : -1;
  bool ok=size>=0 && io->seek(f,0,SEEK_SET)==0 && io->read(&h,1,sizeof(h),f)==sizeof(h) &&
   bb_state_header_layout_ok(&h,(uint64_t)size,magic?magic:"BBSTATE1",0);
  if(io->close(f))ok=false;
  if(!ok)continue;
  info->token=(bb_slot_token){.kind=BB_SLOT_TOKEN_VALID,.source=from,.present=present,
   .crc=h.crc,.bytes=h.bytes,.version=h.version};
  info->used=true;
  break;
 }
 if(!info->used)return;
 info->saved=io->stamp(path,h.crc);
 int n=io->format(candidate,sizeof(candidate),"%s.thm",path);
 if(n<0 || n>=(int)sizeof(candidate))return;
 struct {char magic[8];uint32_t crc,saved,played;uint16_t w,h;} thumb;
 FILE *f=io->open(candidate,"rb");
 if(!f)return;
 bool ok=io->read(&thumb,1,sizeof(thumb),f)==sizeof(thumb) && !memcmp(thumb.magic,"BBTHUMB1",8) &&
  thumb.crc==h.crc && thumb.w && thumb.h && thumb.w<=BB_THUMB_MAX_W && thumb.h<=BB_THUMB_MAX_H &&
  (!pixels || io->read(pixels,2,(size_t)thumb.w*thumb.h,f)==(size_t)thumb.w*thumb.h);
 if(io->close(f))ok=false;
 if(!ok)return;
 info->w=thumb.w;
 info->h=thumb.h;
 info->played=thumb.played;
 if(!info->saved)info->saved=thumb.saved;
}

static void preview(pc_fill_job *job)
{
 board_read *b=(board_read *)job;
 const bb_postcard_inventory *a=b->inventory;
 b->choice=a->pick;
 b->choice.card=job->card;
 b->info=(bb_slot_info){0};
 if(a->pick.ps1) {
  a->system->shell->legacy_continue->postcard_preview(a->base,job->card,b->choice.state,sizeof(b->choice.state),
   &b->info,&b->choice.token.ps1,b->pixels);
  return;
 }
 int n=io->state_path(b->choice.state,sizeof(b->choice.state),a->base,(unsigned)bb_slot_file(job->card),"");
 if(n>=0 && n<(int)sizeof(b->choice.state))
  shared_preview(b->choice.state,a->system->save->state_magic,&b->info,b->pixels);
 b->choice.token.shared=b->info.token;
}

static bool read_card(pc_view *view,board_read *b,bb_postcard_launch *choices,unsigned *unread)
{
 if(!io->fill_done(&b->job))return false;
 int i=b->job.card;
 if(i>=0) {
  choices[i]=b->choice;
  pc_card *c=&view->card[i];
  c->used=b->info.used;
  c->saved=b->info.saved;
  c->played=b->info.played;
  if(c->used && b->info.w && b->pixels)io->picture(c,b->pixels,b->info.w,b->info.h);
  *unread&=~(1u<<i);
  b->job.card=-1;
 }
 return true;
}

/* Borrow disk and save services only for this synchronous call. */
#undef fgetc
#undef ferror
#define history_older io->older_list
#define history_keep_current io->keep
#define malloc io->allocate
#define free io->release
#define snprintf io->format
#define fopen io->open
#define fread io->read
#define fclose io->close
#define fseek io->seek
#define fgetc io->get_byte
#define ferror io->read_error
#include "older_points.inc"
#undef history_older
#undef history_keep_current
#undef malloc
#undef free
#undef snprintf
#undef fopen
#undef fread
#undef fclose
#undef fseek
#undef fgetc
#undef ferror

unsigned bb_postcard_picker_entry(const bb_overlay_imports *imports,void *arg)
{
 if(!imports || imports->abi!=BB_POSTCARD_PICKER_ABI ||
    imports->size!=sizeof(*io) || !imports->table || !arg)return 0;
 const bb_postcard_picker_args *a=arg;
 io=imports->table;
 if(a->older){
  const bb_older_request *r=a->older;
  if(!r->pick)return 1; /* Availability check. No list or texture is retained. */
  return history_choose(r->group,r->path,r->ext,r->probe,r->pick,r->out);
 }
 const bb_postcard_inventory *r=a->inventory;
 u32 edges;
 if(!r || !r->present || !io->poll(&edges) || (edges&KEY_B))return 0;
 pc_view *v=io->allocate(sizeof(*v));
 bb_postcard_launch *choices=io->allocate(PC_SLOTS*sizeof(*choices));
 if(!v || !choices){io->release(v);io->release(choices);return 0;}
 board_read b={.job={.card=-1},.inventory=r,.pixels=io->linear_allocate(BB_THUMB_MAX_W*BB_THUMB_MAX_H*2)};
 unsigned unread=r->present;
 io->board_open(v,false,false,a->game->title,r->system->short_name);
 for(int i=0;i<PC_SLOTS;i++)v->card[i].used=(unread>>i)&1u;
 v->sel=__builtin_ctz(unread);
 io->fill_guard(&b.job);
 bool picked=false;
 u64 last=io->clock();
 io->navigate(PAGE_POSTCARDS_OPEN);
 bool active;
 while((active=io->poll(&edges))) {
  if(read_card(v,&b,choices,&unread) && unread)io->fill_start(&b.job,__builtin_ctz(unread),preview);
  bool ready=v->card[v->sel].used && !(unread&(1u<<v->sel));
  v->nbar=io->bar(v->bar,false,false,ready,false,false);
  u32 keys=io->bar_keys(v,edges);
  if(keys&KEY_B)break;
  if(io->input(v,&keys) && ready) {
   bb_postcard_launch *pick=io->allocate(sizeof(*pick));
   if(pick){
    *pick=choices[v->sel];
    *a->requested=pick;
    picked=true;
    break;
   }
  }
  u64 now=io->clock();
  io->present(v,now-last);
  last=now;
 }
 io->fill_wait(&b.job);
 io->fill_unguard();
 if(b.pixels)io->linear_release(b.pixels);
 if(active) {
  io->board_close(v);
  io->release(v);
 } else *a->deferred_close=v;
 io->release(choices);
 if(active && !picked)io->navigate(PAGE_POSTCARDS_BACK);
 return picked;
}
