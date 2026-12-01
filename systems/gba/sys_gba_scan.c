/* Cartridge scan/identity belongs to the module, never the index worker. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include "bb_system.h"
#include "bb_index.h"
#include "gba_cart.h"
#include "gba_saveid.h"
#include "cold_code.h"

static const bb_system_t *gba_system(void) {return bb_system_by_id("gba");}
int gba_legacy_live_library(unsigned row, gba_legacy_game *game)
{
 if(!bb_index_complete() || bb_index_status()!=BB_INDEX_COMPLETE)return -1;
 const bb_system_t *system=gba_system();
 if(row>=(unsigned)bb_index_count(system))return 0;
 bb_entry entry;
 if(!bb_index_get(system,row,game->path,sizeof(game->path),&entry))return -1;
 snprintf(game->title,sizeof(game->title),"%s",entry.title);
 snprintf(game->code,sizeof(game->code),"%.4s",entry.key+4);
 return 1;
}
static gba_legacy_game *launch_games;
static unsigned launch_count;
static bool launch_complete;
static bool launch_indexed BB_LATE_BSS;
static char launch_path[512];
void gba_legacy_library_clear(void)
{
 free(launch_games);launch_games=NULL;launch_count=0;launch_complete=false;launch_indexed=false;launch_path[0]=0;
}
/* The index is shut down when the session takes ownership of memory. */
void gba_capture_launch(const char *path)
{
 gba_legacy_library_clear();
 if(!path)return;
 if(snprintf(launch_path,sizeof(launch_path),"%s",path)>=(int)sizeof(launch_path))return;
#ifdef __3DS__
 if(gba_library_peers_ready()){
  launch_indexed=launch_complete=true;
  return;
 }
#endif
 if(bb_index_status()!=BB_INDEX_COMPLETE)return;
 unsigned generation=bb_index_generation();
 unsigned count=(unsigned)bb_index_count(gba_system());
 if(count && !(launch_games=calloc(count,sizeof(*launch_games))))return;
 for(unsigned row=0;row<count;row++){
  if(gba_legacy_live_library(row,&launch_games[row])!=1)break;
  launch_count++;
 }
 launch_complete=launch_count==count && bb_index_status()==BB_INDEX_COMPLETE &&
  bb_index_generation()==generation;
}
int gba_legacy_library(const char *path,unsigned row,gba_legacy_game *game)
{
 if(!strcmp(path,launch_path)) {
  if(!launch_complete)return -1;
  if(row>=launch_count)return 0;
  *game=launch_games[row];return 1;
 }
 return gba_legacy_live_library(row,game);
}
BB_MENU_CODE int gba_legacy_find_peer(const char *path,const gba_peer_filter *filter,
                                       gba_peer_cursor *cursor,gba_legacy_game *game)
{
#ifdef __3DS__
 if(launch_indexed && !strcmp(path,launch_path))
  return gba_library_peer(path,filter,cursor,game);
#else
 (void)filter;
#endif
 return gba_legacy_library(path,cursor->next++,game);
}
bb_probe_result bb_gba_probe(const bb_probe_input *in,bb_entry *out)
{
 unsigned char h[192];
 if(!gba_cart_catalog_header(in->path,h))return BB_PROBE_NO;
 const char *name=in->name;snprintf(out->title,sizeof(out->title),"%s",name);
 char *dot=strrchr(out->title,'.');if(dot)*dot=0;
 uint32_t hash=2166136261u;for(const unsigned char *p=(const void *)in->path;*p;p++)hash=(hash^*p)*16777619u;
 gba_saveid_header(h,hash,out->key);
 snprintf(out->cover,sizeof(out->cover),"%.4s",h+0xac);
 return BB_PROBE_YES;
}
bool bb_gba_identify(const char *path,const bb_entry *e,bb_content_id *id,char *error,size_t cap)
{
 unsigned char h[192];
#ifdef __3DS__
 /* Launch identity is verified on the prepared ROM by gba_run. The generic
  * launch preflight only needs to recognize the requested cartridge. */
 if(error && cap && e){
  snprintf(id->key,sizeof(id->key),"%s",e->key);
  id->crc=0;
  return true;
 }
#else
 (void)e;
#endif
 if(gba_saveid_preview(path,h,&id->crc,id->key))return true;
 if(error && cap)snprintf(error,cap,"%s",gba_cart_too_large(path)?gba_cart_error(GBA_CART_TOO_LARGE):"Could not identify cartridge");
 return false;
}
int bb_index_gba_count(void) {return bb_index_count(bb_system_by_id("gba"));}
