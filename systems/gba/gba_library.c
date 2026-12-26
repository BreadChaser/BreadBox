#include "cold_code.h"
#include "bb_names.h"
#include "gba_saveid.h"
#include "app_policy.h"
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include "theme.h"
#include "ui_format.h"
#include "app_paths.h"
#include "app_log.h"
#include "app_config.h"
#include "platform_video.h"
#include "app_input.h"
#include "ui_list.h"
#include "ui_pause.h"
#include "ui.h"
#include "covers.h"
#include "uisound.h"
#include "libui.h"
#include "playlog.h"
#define LIST_HEADER ui_list_context
#include "devtools.h"
#include "bb_index.h"
#include "bb_system.h"
#include "ui_format.h"
#if defined(__has_include)
#if __has_include("gba.h")
#include "gba.h"
#define HAVE_GBA_CORE_HEADER 1
#else
int gba_run(const char *path) __attribute__((weak));
int gba_run(const char *path) { (void)path; return -1; }
const char *gba_error(void) __attribute__((weak));
#endif

#else
int gba_run(const char *path) __attribute__((weak));
int gba_run(const char *path) { (void)path; return -1; }
const char *gba_error(void) __attribute__((weak));
#endif

// Small (the strings live separately): the list stays in memory through a game, so the shelf
// has it at once after one (it was 830 B a game, given back at every game start).
typedef struct { char *path, *title; char id[GBA_ID_LEN+8], code[5]; } gba_entry_t;   /* cover key: made from the path */
static gba_entry_t *entries;
static int count, capacity;
enum { PEER_CODE, PEER_NAME, PEER_SETTINGS, PEER_KEYS };
typedef struct { uint32_t key; unsigned row; } peer_ref;
static peer_ref *peer_refs BB_LATE_BSS;
enum { GBA_BOOT_ROWS = 1024 };
static gba_entry_t *boot_rows BB_LATE_BSS;
static gba_entry_t *kept_rows BB_LATE_BSS;
static size_t kept_bytes BB_LATE_BSS;
#ifdef __3DS__
#define ROWS_ALLOC linearAlloc
#define ROWS_FREE linearFree
#else
#define ROWS_ALLOC malloc
#define ROWS_FREE free
#endif

// One aligned block holds both the rows and all three peer indexes.
static BB_MENU_CODE size_t row_bytes(int n)
{
 return (size_t)n*(sizeof(*entries)+PEER_KEYS*sizeof(*peer_refs));
}
static BB_MENU_CODE void set_rows(gba_entry_t *rows,int n)
{
 entries=rows;
 capacity=rows?n:0;
 peer_refs=rows?(peer_ref *)(rows+n):NULL;
}
static BB_MENU_CODE void drop_rows(void)
{
 if(entries!=boot_rows && entries!=kept_rows)free(entries);
}
static bool peers_ready BB_LATE_BSS;
static void build_peer_index(void);

/* The cover key, "gba/<file name without its extension>": made from the path when asked, never stored per game. */
static void cover_key_of(const char *path, char *key, size_t cap)
{
 const char *stem=strrchr(path,'/');stem=stem?stem+1:path;
 snprintf(key,cap,"gba/%.250s",stem);
 char *ext=strrchr(key,'.');if(ext)*ext=0;
}
// Workers borrow entries only while claimed busy; every mutation drains first.
bool gba_cover_item(int index, bb_cover_item *out)
{
 if(index<0 || index>=count)return false;
 gba_entry_t *g=&entries[index];
 // Output borrows stable strings; publication drains workers before mutation.
 out->title=g->title;out->code=g->code;out->path=g->path;
 cover_key_of(g->path,out->made,sizeof(out->made));out->key=out->made;
 return true;
}

// A to Z once the list has settled (the shelf orders its boxes itself; gba_catalog's rows follow this)
static int title_cmp(const void *a, const void *b)
{
	const gba_entry_t *x = a, *y = b;
	return strcasecmp(x->title, y->title);
}
/* The worker owns the shared directory walk; this list only copies completed
 * records. No ROM, directory, network or cache I/O is needed to give the shelf its games. */
static unsigned index_generation;
static int copied;
static bool was_busy;
static u64 opened_at;

/* The list's names (path and title: about 141 B a game with the "(2001) Nintendo Game Boy Advance/Games/..." folders
 * players use) live in one area taken at the bottom of the heap at boot. A republish between boot and a game made them
 * again there, between the bookcase's big blocks, and split the free heap for the whole game. 96 KB holds about 680
 * such games; the rest goes to the heap (logged once). */
#define GBA_NAMES_BYTES (96u * 1024)
static bb_names *names BB_LATE_BSS;
static char *keep_name(const char *s)
{
	char *p=bb_names_copy(names,s);
 return p?p:strdup(s);
}
static void drop_name(char *p)
{
	if(!bb_names_owns(names,p) && (uintptr_t)p-(uintptr_t)kept_rows>=kept_bytes)free(p);
}
static void entry_free(gba_entry_t *g)
{
 drop_name(g->path);drop_name(g->title);
 g->path=g->title=NULL;
}
// After the menu releases its textures, place the larger catalog in one low
// linear block, like the kept spines. The game can use the whole main heap
// again. Peer queries for legacy saves still need the sorted rows at launch.
BB_MENU_CODE void gba_library_release(void)
{
 if(count<=GBA_BOOT_ROWS || entries==kept_rows)return;
 size_t bytes=row_bytes(count);
 for(int i=0;i<count;i++) {
  if(!bb_names_owns(names,entries[i].path))bytes+=strlen(entries[i].path)+1;
  if(!bb_names_owns(names,entries[i].title))bytes+=strlen(entries[i].title)+1;
 }
 gba_entry_t *next=ROWS_ALLOC(bytes);
 if(!next)return; // leave the working catalog intact
 memcpy(next,entries,count*sizeof(*entries));
 if(peers_ready)memcpy(next+count,peer_refs,PEER_KEYS*(size_t)count*sizeof(*peer_refs));
 char *dst=(char *)next+row_bytes(count);
 for(int i=0;i<count;i++) {
  char **fields[]={&next[i].path,&next[i].title};
  for(int j=0;j<2;j++) {
   char *src=*fields[j];
   if(bb_names_owns(names,src))continue;
   size_t len=strlen(src)+1;
   memcpy(dst,src,len);
   *fields[j]=dst;dst+=len;
   drop_name(src);
  }
 }
 drop_rows();
 if(kept_rows)ROWS_FREE(kept_rows);
 kept_rows=next;kept_bytes=bytes;
 set_rows(next,count);
}

// Reserve ordinary libraries before the menu takes its large blocks.
BB_MENU_CODE bool gba_library_boot(void)
{
	if (!names) names = calloc(1, sizeof *names);
	if (names) bb_names_init(names,GBA_NAMES_BYTES,"GBA library area full: further names on the heap");   /* first: the bottom of the heap */
 if(!entries) {
  boot_rows=malloc(row_bytes(GBA_BOOT_ROWS));
  set_rows(boot_rows,GBA_BOOT_ROWS);
 }
 return true;
}
static bool room_for_one(int available)
{
 if(count<capacity)return true;
 // Avoid copying the whole table for every new file on a live scan.
 int want=capacity+capacity/4;
 if(want<available)want=available;
 if(want<=count)return false;
 gba_entry_t *more=malloc(row_bytes(want));
 if(!more)return false;
 if(count)memcpy(more,entries,count*sizeof(*entries));
 drop_rows();
 set_rows(more,want);
 peers_ready=false;
 return true;
}

static bool sync_index(void)
{
 bool metadata = playlog_poll_adoptions();
 unsigned generation = bb_index_system_generation(bb_system_by_id("gba"));
 int available = bb_index_gba_count();
 bool more = (generation != index_generation && (bb_index_complete() || available)) || (copied < available);
 bool settles = was_busy && bb_index_complete() && !more;
 bool changed = metadata;
 if(generation==index_generation && !more && !settles) {
  if(!peers_ready && count && count==available && bb_index_status()==BB_INDEX_COMPLETE)
   build_peer_index();
  return metadata;   // nothing to copy: no covers' drain (it waited for their worker, seconds on the Old 3DS)
 }
 if (!covers_library_try_begin()) return false;
 if (generation != index_generation) {
  for(int i=0;i<count;i++)entry_free(&entries[i]);
  drop_rows();
  if(kept_rows)ROWS_FREE(kept_rows);
  kept_rows=NULL;kept_bytes=0;
  set_rows(boot_rows,GBA_BOOT_ROWS);
  bb_names_reset(names);   /* every name of the old list is gone: the new list refills the area */
  index_generation = generation; copied = count = 0;
  peers_ready = false;
  was_busy = true; changed = true;
 }
 for (int budget = 0; copied < available && budget < 32; budget++) {
  bb_entry entry;
  char path[PATH_LEN], title[256];
  if (!room_for_one(available))break;
  if (!bb_index_get(bb_system_by_id("gba"),copied,path,sizeof(path),&entry))break;
  gba_entry_t *g = &entries[count];
  memset(g,0,sizeof(*g));
  char code[5];snprintf(code,sizeof(code),"%.4s",entry.cover);strcpy(g->code,code);
  const char *stem=strrchr(path,'/');stem=stem?stem+1:path;
  ui_clean_title(stem, title, sizeof(title));
  if (!title[0]) snprintf(title, sizeof(title), "Game Boy Advance");
  g->path=keep_name(path);g->title=keep_name(title);
  if(!g->path || !g->title){entry_free(g);break;}
  snprintf(g->id,sizeof(g->id),"gba:%.*s",(int)(sizeof(g->id)-sizeof("gba:")),entry.key);
  playlog_adopt_key_later(entry.key,g->id);
  playlog_adopt_key_later(code[0]?code:g->title,g->id);
  count++; copied++; changed = true; peers_ready = false;
 }
 bool busy = !bb_index_complete() || (copied < available);
 if (was_busy && !busy) {
  if (!covers_library_begin()) {covers_library_end();return changed;}
  if(count>1)qsort(entries, count, sizeof(entries[0]), title_cmp);
  build_peer_index();
  covers_library_end();
  log_printf("gba-library: phase=list-ready count=%d of %d%s ms=%llu\n", count, available,
   bb_index_status()==BB_INDEX_LIMITED || bb_index_status()==BB_INDEX_ERROR ? " (scan incomplete)" : "", (unsigned long long)(osGetTime()-opened_at));
  changed = true;
 }
 was_busy = busy;
 covers_library_end();
 return changed;
}

/* The list is final when the scan is complete and the published subset is sorted. */
BB_LATE_COLD bool gba_library_final(void)
{
 return bb_index_complete() && !was_busy && index_generation==bb_index_system_generation(bb_system_by_id("gba")) &&
        copied>=bb_index_gba_count();
}

/* Developer lookup uses the same cleaned library names, never a second scan. */
bool gba_remote_resolve(const char *title, char *path, size_t cap)
{
 sync_index(); /* never spin on a covers worker still finishing its I/O */
 int found=-1, matches=0;
 for(int i=0;i<count;i++) {
  if(!strcasecmp(entries[i].title,title)) {found=i;matches=1;break;}
  for(const char *p=entries[i].title;*p;p++)if(!strncasecmp(p,title,strlen(title))) {found=i;matches++;break;}
 }
 if(matches!=1)return false;
 snprintf(path,cap,"%s",entries[found].path);return true;
}

bool gba_library_poll(void)
{
 if(!opened_at)opened_at=osGetTime();
 u64 start=svcGetSystemTick();bool changed=sync_index();
 if(changed)log_printf("gba-library: phase=publish count=%d us=%lu scanning=%d\n",count,
  (unsigned long)((svcGetSystemTick()-start)*1000000/SYSCLOCK_ARM11),bb_index_busy());
 return changed;
}

bool gba_catalog(int row,bb_catalog_item *out)
{
 // Catalog reads never publish, sort, drain covers or touch the SD card.
 if(row<0 || row>=count)return false;
 gba_entry_t *g=&entries[row];
 ui_copy_text(out->title,sizeof(out->title),g->title);
 ui_copy_text(out->key,sizeof(out->key),g->id);
 ui_copy_text(out->path,sizeof(out->path),g->path);
 out->cover_id=bb_system_cover_id(bb_system_by_id("gba"),row);return true;
}


static BB_MENU_CODE uint32_t folded_key(const char *text, size_t len)
{
 uint32_t key=2166136261u;
 for(size_t i=0;i<len;i++) {
  unsigned char c=text[i];
  key=(key^(c>='A' && c<='Z'?c+'a'-'A':c))*16777619u;
 }
 return key;
}

static BB_MENU_CODE int peer_order(const void *a,const void *b)
{
 const peer_ref *x=a,*y=b;
 if(x->key!=y->key)return x->key<y->key?-1:1;
 return (int)x->row-(int)y->row;
}

static BB_MENU_CODE void build_peer_index(void)
{
 peers_ready=count && count==bb_index_gba_count() && bb_index_status()==BB_INDEX_COMPLETE;
 if(!peers_ready)return;
 for(unsigned row=0;row<(unsigned)count;row++){
  const char *path=entries[row].path;
  const char *stem=strrchr(path,'/');
  stem=stem?stem+1:path;
  const char *dot=strrchr(stem,'.');
  size_t len=dot?(size_t)(dot-stem):strlen(stem);
  (peer_refs + PEER_CODE * count)[row]=(peer_ref){folded_key(entries[row].id+8,4),row};
  (peer_refs + PEER_NAME * count)[row]=(peer_ref){folded_key(stem,len),row};
  (peer_refs + PEER_SETTINGS * count)[row]=(peer_ref){gba_peer_path_key(path),row};
 }
 for(unsigned key=0;key<PEER_KEYS;key++)
  qsort((peer_refs + key * count),count,sizeof((peer_refs + key * count)[0]),peer_order);
}

BB_MENU_CODE bool gba_library_peers_ready(void)
{
 return peers_ready && gba_library_final() && count==bb_index_gba_count() &&
        bb_index_status()==BB_INDEX_COMPLETE;
}

static BB_MENU_CODE unsigned peer_bound(unsigned kind,uint32_t key,bool end)
{
 unsigned low=0,high=count;
 while(low<high){
  unsigned row=low+(high-low)/2;
  uint32_t at=(peer_refs + kind * count)[row].key;
  if(at<key || (end && at==key))low=row+1;
  else high=row;
 }
 return low;
}

static BB_MENU_CODE void peer_range(gba_peer_cursor *cursor,unsigned kind,uint32_t key)
{
 cursor->first[kind]=peer_bound(kind,key,false);
 cursor->end[kind]=peer_bound(kind,key,true);
}

BB_MENU_CODE int gba_library_peer(const char *path,const gba_peer_filter *filter,gba_peer_cursor *cursor,
                                 gba_legacy_game *out)
{
 if(!cursor->started){
  cursor->started=true;
  if(filter->code)peer_range(cursor,PEER_CODE,folded_key(filter->code,4));
  if(filter->basename)peer_range(cursor,PEER_NAME,folded_key(filter->basename,strlen(filter->basename)));
  if(filter->settings)peer_range(cursor,PEER_SETTINGS,gba_peer_path_key(path));
 }
 unsigned row=count;
 for(unsigned kind=0;kind<PEER_KEYS;kind++){
  if(cursor->first[kind]==cursor->end[kind])continue;
  unsigned candidate=(peer_refs + kind * count)[cursor->first[kind]].row;
  if(candidate<row)row=candidate;
 }
 if(row==(unsigned)count)return 0;
 for(unsigned kind=0;kind<PEER_KEYS;kind++)
  if(cursor->first[kind]<cursor->end[kind] && (peer_refs + kind * count)[cursor->first[kind]].row==row)
   cursor->first[kind]++;
 const gba_entry_t *game=&entries[row];
 if(snprintf(out->path,sizeof(out->path),"%s",game->path)>=(int)sizeof(out->path))return -1;
 snprintf(out->title,sizeof(out->title),"%s",game->title);
 snprintf(out->code,sizeof(out->code),"%.4s",game->id+8);
 return 1;
}
