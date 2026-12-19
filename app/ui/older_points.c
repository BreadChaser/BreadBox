#include "history.h"
#include "bb_point_reader.h"
#include "bb_paths.h"
#include <zlib.h>
#include <sys/stat.h>
#include "app_policy.h"
#include "safefile.h"
#include "cold_code.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#ifdef __3DS__
#include <3ds.h>
BB_MENU_OBJECT_TEXT_CONST;
#else
#include "older_points.inc"
#endif

/* Shared by both state formats. The recovery file stays next to Continue
 * until the next rotation. Expose it immediately, without moving it on B. */
BB_MENU_CODE int history_older(const char *group,const char *current,hist_entry_t *out,
 int limit,hist_probe probe)
{
 if(limit<1)return 0;
 if(history_archive_pending(group))return -1;
 hist_entry_t previous={0};
 bool have=snprintf(previous.path,sizeof previous.path,"%s.bak",current)<(int)sizeof previous.path &&
  probe(&previous,true,false);
 if(have && limit==1){out[0]=previous;return 1;}
 hist_entry_t *all=malloc(3*HIST_RING*sizeof *all);
 if(!all)return -1;
 int count=history_list(group,false,all,3*HIST_RING),n=0,used[2]={0};
 if(count<0 && !have){free(all);return -1;}
 for(int i=0;i<count && n<limit;i++){
  hist_entry_t *e=&all[i];
  if(e->archive_held || !strcmp(e->ext,".sav") || !probe(e,false,false))continue;
  if(have && previous.when>=e->when){if(used[1]++<HIST_RING)out[n++]=previous;have=false;}
  if(n<limit && used[hist_auto(e->kind)]++<HIST_RING)out[n++]=*e;
 }
 if(have && n<limit && used[1]<HIST_RING)out[n++]=previous;
 free(all);
 return n;
}

BB_MENU_CODE bb_point_stamp history_backup_stamp(const char *bak,bb_stamp_reader read_stamp)
{
 char path[SAFE_PATH_CAP];size_t len=strlen(bak);
 if(len<4 || len>=sizeof(path))return (bb_point_stamp){0};
 memcpy(path,bak,len-4);path[len-4]=0;
 bb_point_stamp stamp=read_stamp(path,true);
 bb_state_header h;FILE *f=fopen(bak,"rb");
 bool ok=f && fread(&h,1,sizeof(h),f)==sizeof(h);
 if(f && fclose(f))ok=false;
 if(!ok)return (bb_point_stamp){0};
 /* Any recorded time counts: a console whose clock was never set still wrote a true stamp for its own order and
  * cause. Dates before the app existed are hidden where they are shown (history_display_time), not refused here. */
 if(h.crc==stamp.crc && stamp.saved)return stamp;
 stamp=read_stamp(path,false);
 if(h.crc==stamp.crc && stamp.saved)return stamp;
 stamp=bb_point_backup_time(path);
 if(h.crc==stamp.crc && stamp.saved)return stamp;
#ifdef __3DS__
 uint64_t when=0;archive_getmtime(bak,&when);
#else
 struct stat st;time_t when=stat(bak,&st)?0:st.st_mtime;
#endif
 /* Zero asks the archiver to use the time of the move. Keep unknown dates unknown. */
 return (bb_point_stamp){h.crc,when>0?when:1,0};
}

/* An explicit Older restore needs a verified copy before changing the core.
 * A cut during the copy leaves only an ignored stage and the original.
 * Never let trimming the new entry remove the state about to be loaded. */
BB_MENU_CODE bool history_keep_current(const char *group,const char *path,const char *ext,
 time_t when,const char *spare,hist_kind_t kind)
{
 long size;char stage[SAFE_PATH_CAP];
 if(safe_name(path,&size)!=SAFE_NAME_PRESENT || size<=0 ||
    !history_next(group,kind,ext,when,stage,sizeof stage))return false;
 char *name=strrchr(stage,'/');
 if(!name)return false;
 strcpy(name+1,".keep");
 if(!safe_copy_stage(path,stage,size))return false;
 char from[SAFE_PATH_CAP],picture[SAFE_PATH_CAP];long bytes;
 bool copied=snprintf(from,sizeof from,"%s.thm",path)<(int)sizeof from &&
  snprintf(picture,sizeof picture,"%s.thm",stage)<(int)sizeof picture &&
  safe_name(from,&bytes)==SAFE_NAME_PRESENT && bytes>0 && bytes<=256*240*2+32 && safe_copy_stage(from,picture,bytes);
 return history_adopt_sparing(group,kind,ext,stage,copied?picture:NULL,when,NULL,spare);
}

/* PlayStation stamps pauses as timed and HOME/lid close as leaving. */
static hist_kind_t ring_label_kind(hist_kind_t kind)
{
 if(kind==HIST_PAUSE)return HIST_TIMER;
 if(kind==HIST_HOME || kind==HIST_SLEEP)return HIST_EXIT;
 return kind;
}

BB_MENU_CODE const char *history_ring_tag(hist_kind_t k)
{
	static const char *const tag[] BB_MENU_CONST = {
		[HIST_TIMER]="While playing", [HIST_EXIT]="On quit", [HIST_LOAD]="Before load",
		[HIST_SAVE]="Before save", [HIST_RESET]="Before reset", [HIST_START]="Before start over",
		[HIST_DELETE]="Before toss", [HIST_RESTORE]="Before restore" };
	k=ring_label_kind(k);
	return (unsigned)k<sizeof(tag)/sizeof(*tag) && tag[k]?tag[k]:"";
}

// why an automatic save exists, in words
BB_MENU_CODE void history_ring_why(char *out, size_t len, const hist_entry_t *e)
{
	int file,slot=-1;
 if(sscanf(e->ext,".state%d",&file)==1)slot=bb_slot_card(file);
 else if(sscanf(e->ext,".st%d",&file)==1)slot=bb_ps1_slot_card(file);
 if(slot<0 && (e->kind==HIST_SAVE || e->kind==HIST_DELETE)){
  snprintf(out,len,"%s",history_ring_tag(e->kind));return;
 }
	switch (ring_label_kind(e->kind)) {
	case HIST_TIMER: snprintf(out, len, "Auto-saved while you played"); break;
	case HIST_EXIT: snprintf(out, len, "Taken when you left the game"); break;
	case HIST_LOAD: snprintf(out, len, "Before you loaded a save"); break;
	case HIST_SAVE: snprintf(out, len, "Postcard %d before you saved over it", SLOT_NO(slot)); break;
	case HIST_RESET: snprintf(out, len, "Before the game was reset"); break;
	case HIST_START: snprintf(out, len, "Your old spot when you chose Start game"); break;
	case HIST_DELETE: snprintf(out, len, "Postcard %d before you tossed it", SLOT_NO(slot)); break;
	case HIST_RESTORE: snprintf(out, len, "Before you went back to an older save"); break;
	default: snprintf(out, len, "-"); break;
	}
}

BB_MENU_CODE const char *history_card_kind(hist_kind_t k)
{
	return k == HIST_CARD_SESSION ? "When you started" : k == HIST_CARD_DAY ? "First of the day" : "Kept for you";
}

// "12 min ago", "3 h ago", else the date
BB_MENU_CODE void history_age_text(char *out, size_t len, uint32_t saved)
{
	saved = history_display_time(saved);
	time_t now = time(NULL);
	if (saved && (time_t)saved <= now && now - saved < 60)
		snprintf(out, len, "just now");
	else if (saved && (time_t)saved <= now && now - saved < 3600)
		snprintf(out, len, "%d min ago", (int)((now - saved) / 60));
	else if (saved && (time_t)saved <= now && now - saved < 12 * 3600)
		snprintf(out, len, "%d h ago", (int)((now - saved) / 3600));
	else {
		time_t tt = saved;
		struct tm *tm = gmtime(&tt);   // the 3DS clock is local time already
		if (!saved || !tm)
			snprintf(out, len, "-");
		else
			strftime(out, len, "%b %d  %H:%M", tm);
	}
}
/* The backup survives a refused rotation. In that case keep its own
 * picture and stamp instead of replacing them with the outgoing ones. */
static BB_MENU_CODE bool history_rotate_picture(const char *path,uint32_t outgoing)
{
 char p[SAFE_PATH_CAP],backup[SAFE_PATH_CAP];bb_state_header h;
 if(!safe_candidate_path(backup,path,SAFE_BACKUP))return false;
 FILE *f=fopen(backup,"rb");if(!f)return false;
 bool rotate=fread(&h,sizeof h,1,f)==1 && h.crc==outgoing;
 if(fclose(f) || !rotate)return false;
 snprintf(p,sizeof p,"%s.thm",path);
 long bytes;
 if(safe_candidate_path(backup,p,SAFE_BACKUP) && safe_name(p,&bytes)==SAFE_NAME_PRESENT &&
    bytes>0 && (size_t)bytes<=sizeof(bb_thumb_header)+256*240*2)
  safe_copy_stage(p,backup,bytes);
 return true;
}

typedef bb_state_header state_header;
typedef bb_thumb_header thumb_header;
BB_FRAME_SPEED BB_MENU_CODE int history_stream(FILE *f,size_t n,const char *magic,const unsigned char *owner,bool with_owner)
{
 state_header h;unsigned char small[1024];
 if(fseek(f,0,SEEK_SET)!=0 || fread(&h,sizeof(h),1,f)!=1)return -1;
 if(!bb_state_header_layout_ok(&h,n,magic,magic?(owner?2:1):0))return 0;
 size_t cap=h.bytes>32768?262144:h.bytes>sizeof(small)?32768:sizeof(small);
 unsigned char *chunk=cap>sizeof(small)?malloc(cap):NULL;
 if(!chunk && cap>32768)chunk=malloc(cap=32768);
 if(!chunk){chunk=small;cap=sizeof(small);}
 uLong crc=crc32(0,NULL,0);int res=1;
 for(size_t left=h.bytes;left;){
  size_t k=left<cap?left:cap;
  size_t got=fread(chunk,1,k,f);safe_worker_note(got);
  if(got!=k){res=-1;break;}
  crc=crc32(crc,chunk,(uInt)k);left-=k;
 }
 if(res==1 && crc!=h.crc)res=0;
 if(res==1 && with_owner && owner)
  res=fread(small,1,BB_STATE_OWNER_BYTES,f)!=BB_STATE_OWNER_BYTES?-1:!memcmp(small,owner,BB_STATE_OWNER_BYTES);
 if(chunk!=small)free(chunk);
 return res;
}
static BB_FRAME_SPEED BB_MENU_CODE bool raw_file_crc(const char *path,uint32_t *crc_out,uint32_t *bytes_out)
{
 FILE *f=fopen(path,"rb");if(!f)return false;(void)setvbuf(f,NULL,_IONBF,0);
 unsigned char small[2048],*buf=malloc(262144);size_t cap=buf?262144:(buf=malloc(32768))?32768:sizeof(small);if(!buf)buf=small;
 uLong crc=crc32(0,NULL,0);size_t total=0,n;
 while((n=fread(buf,1,cap,f))>0){crc=crc32(crc,buf,(uInt)n);total+=n;if(n<cap)break;}
 bool ok=!ferror(f);if(fclose(f))ok=false;if(buf!=small)free(buf);
 if(ok){*crc_out=(uint32_t)crc;*bytes_out=(uint32_t)total;}
 return ok;
}
static BB_MENU_CODE int slot_peek_copy(FILE *f,size_t n,const state_header *h,const unsigned char *expected)
{
 if(n!=sizeof(*h)+h->bytes+(h->version==2?BB_STATE_OWNER_BYTES:0))return 0;
 if(!expected)return 1;
 unsigned char owner[BB_STATE_OWNER_BYTES];
 if(fseek(f,(long)(sizeof(*h)+h->bytes),SEEK_SET)!=0 || fread(owner,1,sizeof(owner),f)!=sizeof(owner))return -1;
 return !memcmp(owner,expected,sizeof(owner));
}
static bool thumb_head_valid(FILE *f,uint32_t crc,thumb_header *t)
{
 struct stat ts;
 return !fstat(fileno(f),&ts) && fread(t,1,sizeof(*t),f)==sizeof(*t) && !memcmp(t->magic,"BBTHUMB1",8) &&
  t->crc==crc && t->w && t->h && t->w<=BB_THUMB_MAX_W && t->h<=BB_THUMB_MAX_H &&
  ts.st_size==(off_t)(sizeof(*t)+(size_t)t->w*t->h*2);
}
BB_MENU_CODE bool history_slot(const char *path,const bb_point_reader *reader,bb_slot_info *info,uint16_t *px,bool verify_payload)
{
 char p[544];state_header h,best_h={0};thumb_header t;unsigned present;
 memset(info,0,sizeof(*info));
 safe_name_t names=safe_candidates(path,&present);
 info->used=names!=SAFE_NAME_ABSENT;
 if(names==SAFE_NAME_ABSENT){info->token.kind=BB_SLOT_TOKEN_EMPTY;return true;}
 if(!present)return true;
 bool have_h=false,read_err=false;
 for(safe_source_t step=SAFE_CURRENT;step<=SAFE_TEMP;step++){
  safe_source_t from=safe_order(step,reader->resume && !(present&(1u<<SAFE_CURRENT)));
  if(!(present & (1u<<from)) || !safe_candidate_path(p,path,from))continue;
  FILE *f=fopen(p,"rb");struct stat st;
  if(!f || fstat(fileno(f),&st)){if(f)fclose(f);read_err=true;continue;}
  bool got_h=fread(&h,1,sizeof(h),f)==sizeof(h);
  int v=!got_h?(ferror(f)?-1:0):!reader->valid(&h)?0:(verify_payload || (!reader->resume && from==SAFE_TEMP))?history_stream(f,st.st_size,reader->magic,reader->owner,true):slot_peek_copy(f,st.st_size,&h,reader->owner);
  if(fclose(f))v=-1;
  if(v==1){best_h=h;have_h=true;if(names==SAFE_NAME_PRESENT)info->token=(bb_slot_token){.kind=BB_SLOT_TOKEN_VALID,.source=(uint8_t)from,.present=(uint8_t)present,.crc=h.crc,.version=h.version,.bytes=h.bytes};break;}
  if(v<0)read_err=true;
  if(got_h && !have_h && !memcmp(h.magic,reader->magic,8)){best_h=h;have_h=true;}
 }
 if((!reader->resume || verify_payload) && info->token.kind==BB_SLOT_TOKEN_NONE && names==SAFE_NAME_PRESENT && !read_err){
  safe_source_t first=(safe_source_t)__builtin_ctz(present);uint32_t rcrc=0,rbytes=0;
  if(safe_candidate_path(p,path,first) && raw_file_crc(p,&rcrc,&rbytes))info->token=(bb_slot_token){.kind=BB_SLOT_TOKEN_RAW,.source=(uint8_t)first,.present=(uint8_t)present,.crc=rcrc,.bytes=rbytes};
 }
 if(!have_h)return true;
 bb_point_stamp stamp=reader->stamp(path,false);
 if(stamp.crc==best_h.crc)info->saved=stamp.saved;
 if(snprintf(p,sizeof(p),"%s.thm",path)>=(int)sizeof(p))return true;
 FILE *f=fopen(p,"rb");
 bool ok=f && thumb_head_valid(f,best_h.crc,&t) && (!px || fread(px,2,(size_t)t.w*t.h,f)==(size_t)t.w*t.h);
 if(f)fclose(f);
 if(ok){info->w=t.w;info->h=t.h;info->played=t.played;if(!info->saved)info->saved=t.saved;}
 return true;
}
BB_MENU_CODE safe_name_t history_sidecar(const void *state, const char *suffix, FILE *f, time_t *saved)
{
 const state_header *h=state;
 if(!strcmp(suffix,".time")){
  uint32_t stamp[2];
  if(fread(stamp,1,sizeof(stamp),f)==sizeof(stamp)){if(stamp[0]!=h->crc)return SAFE_NAME_ABSENT;*saved=stamp[1];return SAFE_NAME_PRESENT;}
 }else{
  thumb_header t;
  if(thumb_head_valid(f,h->crc,&t)){*saved=t.saved;return SAFE_NAME_PRESENT;}
  if(!ferror(f))return SAFE_NAME_ABSENT;
 }
 return feof(f) && !ferror(f)?SAFE_NAME_ABSENT:SAFE_NAME_UNREADABLE;
}
BB_MENU_CODE bool history_matches(const char *source_path,const void *data,size_t size,safe_source_t selected,unsigned present,const void *exp_ptr,bool (*header_valid)(const void *))
{
 const bb_slot_token *exp=exp_ptr;
 if(!exp || exp->kind==BB_SLOT_TOKEN_NONE)return false;
 if(!source_path)return exp->kind==BB_SLOT_TOKEN_EMPTY;
 if(exp->source!=selected || exp->present!=present)return false;
 if(size>0){
  if(exp->kind!=BB_SLOT_TOKEN_VALID)return false;
  state_header h;
  if(data)memcpy(&h,data,sizeof(h));
  else{FILE *f=fopen(source_path,"rb");bool ok=f && fread(&h,1,sizeof(h),f)==sizeof(h);if(f && fclose(f))ok=false;if(!ok || !header_valid(&h))return false;}
  return h.crc==exp->crc && h.version==exp->version && h.bytes==exp->bytes;
 }
 uint32_t rcrc=0,rbytes=0;return exp->kind==BB_SLOT_TOKEN_RAW && raw_file_crc(source_path,&rcrc,&rbytes) && rcrc==exp->crc && rbytes==exp->bytes;
}
BB_MENU_CODE bool history_probe_cart(hist_entry_t *e,bool previous,const bb_point_reader *reader)
{
 if(!previous && strncmp(e->ext,".state",6))return false;
 FILE *f=fopen(e->path,"rb");
 if(!f)return false;
 struct stat st;state_header h;
 bool good=!fstat(fileno(f),&st) && fread(&h,sizeof h,1,f)==1 && reader->valid(&h) &&
  slot_peek_copy(f,st.st_size,&h,reader->owner)==1;
 if(fclose(f) || !good)return false;
 if(previous){
  bb_point_stamp stamp=history_backup_stamp(e->path,reader->stamp);
  e->when=stamp.saved;e->kind=point_cause(stamp);
 }
 return true;
}
/* Raw battery formats have no common directory. A full erase is observable,
 * a game-specific partial deletion is not. Keep a verified pin before either
 * erased value replaces a nonblank image. */
static BB_FRAME_SPEED BB_MENU_CODE bool erased(const unsigned char *p,size_t ram_bytes)
{
 if(p[0]!=0 && p[0]!=255)return false;
 return ram_bytes==1 || !memcmp(p,p+1,ram_bytes-1);
}
BB_FRAME_SPEED BB_MENU_CODE bool history_protect_erase(const char *key,const void *old,const unsigned char *next,size_t ram_bytes)
{
 if(erased(next,ram_bytes) && !erased(old,ram_bytes)){
  char path[320],stage[SAFE_PATH_CAP];
  if(!history_next(key,HIST_CARD_PIN,".sav",0,path,sizeof path))return false;
  strcpy(stage,path);
  char *name=strrchr(stage,'/');
  if(!name)return false;
  strcpy(name+1,".pin");
  if(!safe_publish_new(path,stage,old,ram_bytes,NULL,0))return false;
  history_added(key,path);
 }
 return true;
}
BB_MENU_CODE void history_publish_stamp(const char *path,bb_point_stamp point,bb_stamp_reader read_stamp)
{
 char p[544];point_times pair={.current=point,.previous=read_stamp(path,false)};
 if(!history_rotate_picture(path,pair.previous.crc))pair.previous=read_stamp(path,true);
 pair.check=crc32(0,(const Bytef *)&pair,offsetof(point_times,check));
 if(snprintf(p,sizeof(p),"%s.time",path)<(int)sizeof(p))safe_write_sidecar(p,&pair,sizeof(pair));
}

BB_MENU_CODE bool history_retire_cart(const char *key,const char *bak,bb_stamp_reader stamp_read)
{
 bb_point_stamp stamp=history_backup_stamp(bak,stamp_read);
 char picture[544];snprintf(picture,sizeof picture,"%.*s.thm.bak",(int)strlen(bak)-4,bak);
 return history_adopt_sparing(key,point_cause(stamp),".state10",bak,picture,stamp.saved,NULL,NULL);
}

/* The writer has rotated the verified old postcard to .bak. Wait for
 * a readable replacement before moving that recovery file. The outgoing
 * picture and timestamp still belong to the old slot at this point. */
BB_MENU_CODE void history_saved_over(const char *group,const char *path,unsigned slot,const safe_format_t *fmt)
{
 char bak[SAFE_PATH_CAP],ext[16],picture[SAFE_PATH_CAP],stage[SAFE_PATH_CAP];
 if(!safe_candidate_path(bak,path,SAFE_BACKUP) || safe_name(bak,NULL)!=SAFE_NAME_PRESENT ||
    safe_check_state_copy(path,fmt)!=SAFE_LOADED || safe_check_state_copy(bak,fmt)!=SAFE_LOADED)return;
 bb_point_stamp stamp=history_backup_stamp(bak,bb_point_time);
 snprintf(ext,sizeof ext,BBP_STATE_EXT_FMT,slot);
 snprintf(picture,sizeof picture,"%s.thm",path);
 const char *copy=NULL;
 FILE *f=fopen(picture,"rb");
 if(f){
  thumb_header h;
  bool matches=thumb_head_valid(f,stamp.crc,&h);
  if(fclose(f))return;
  if(matches){
   if(!safe_candidate_path(stage,picture,SAFE_BACKUP) ||
      !safe_copy_stage(picture,stage,sizeof h+h.w*h.h*2))return;
   copy=stage;
  }
 }
 history_adopt(group,HIST_SAVE,ext,bak,copy,stamp.saved,NULL);
}
