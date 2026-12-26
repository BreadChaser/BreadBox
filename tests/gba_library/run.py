#!/usr/bin/env python3
"""The GBA list the shelf reads (gba_catalog), copied from a growing index worker snapshot."""
from pathlib import Path
import subprocess,sys,tempfile
root=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(root/'tests/look_equivalence'))
from extract import function
s=(root/'systems/gba/gba_library.c').read_text()
s=s[s.index('// Small (the strings'):]   # the list the shelf reads (gba_catalog) and its index sync
prefix=r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdarg.h>
#include "bb_system.h"
#include "gba_saveid.h"
#include "cold_code.h"
#include "ui_format.h"
#include "bb_names.h"
const bb_system_t *bb_system_by_id(const char *id) {(void)id;return NULL;}
#define PATH_LEN 512
void gba_saveid_header(const unsigned char h[192],uint32_t crc,char id[GBA_ID_LEN]) {(void)h;(void)crc;snprintf(id,GBA_ID_LEN,"gba-TEST-12345678");}
static void playlog_adopt_key_later(const char *old,const char *next) {(void)old;(void)next;}
typedef struct {char *title,*cover_key,*group;int ndiscs;char *discs[8];} game_t;
static bool covers_library_try_begin(void) {return true;}
static bool playlog_poll_adoptions(void) {return false;}
int bb_system_cover_id(const bb_system_t *s,int row) {(void)s;return row;}
static bool covers_library_begin(void) {return true;}
static void covers_library_end(void) {}
typedef uint32_t u32; typedef uint64_t u64;
static struct { char games_dir[512]; } g_cfg;
static unsigned generation=1;
static int available;
static bool busy=true;
static unsigned bb_index_generation(void) { return generation; }
static unsigned bb_index_system_generation(const bb_system_t *s) { (void)s; return generation; }
static int bb_index_gba_count(void) { return available; }
static bool bb_index_busy(void) { return busy; }
enum { BB_INDEX_COMPLETE, BB_INDEX_LIMITED, BB_INDEX_ERROR };
static int scan_status=BB_INDEX_COMPLETE;
static int bb_index_status(void) {return scan_status;}
static bool bb_index_complete(void) { return !busy; }
static void bb_index_start(const char *r,bool refresh) { (void)r;(void)refresh; }
static bool bb_index_get(const bb_system_t *system,int i,char *p,size_t cap,bb_entry *entry) {
 (void)system;unsigned char h[192];
 assert(i>=0 && i<available);snprintf(p,cap,"roms/Game %04d.gba",2000-i);
 memset(h,0,192); memcpy(h+0xac,"TEST",4); snprintf(entry->key,sizeof(entry->key),"gba-%s-%08x",i?"TEST":"ONLY",i);snprintf(entry->cover,sizeof(entry->cover),"TEST");return true;
}
static bool playlog_favourite(const char *key) { (void)key;return true; }
static u32 playlog_seconds(const char *key) { (void)key;return 0; }
static u32 playlog_last(const char *key) { (void)key;return 0; }
#define SYSCLOCK_ARM11 268111856ULL
static u64 svcGetSystemTick(void) {return 1000;}
static u64 osGetTime(void) { return 1000; }
static void log_printf(const char *fmt,...) { (void)fmt; }
'''
# Route the real growing GBA presentation through the shared dispatcher with the
# populated-Library hint (false). Before RC5b this only polled playlog adoptions.
adapter=(root/'systems/gba/sys_gba.c').read_text()
adapter=function(adapter,'gba_library_poll_adapter')
index=(root/'app/ui/bb_index.c').read_text()
dispatch=index[index.index('static bool publication_pending;'):index.index('bool bb_index_busy(')]
s += "\n" + adapter + r'''
static const bb_shell_ops shell={.poll_library=gba_library_poll_adapter};
static const bb_system_t gba_system={.id="gba",.shell=&shell};
const bb_system_t *const bb_systems[]={&gba_system};
const unsigned bb_system_count=1;
static void bb_index_service(void) {}
''' + dispatch
main=r'''
int main(void) {
 /* BB_GBA_RESERVED: the shell's boot reservation first (production); without it, the growing list (fallback) */
 bool reserved=getenv("BB_GBA_RESERVED")!=NULL;
 if(reserved)assert(gba_library_boot() && entries && capacity==GBA_BOOT_ROWS);
 gba_entry_t *const boot=entries;
 peer_ref *const boot_peers=peer_refs;

 available=100;
 assert(bb_index_poll(false)); assert(count==32 && was_busy);
 bb_catalog_item item;assert(gba_catalog(0,&item));assert(count==32 && copied==32);
 bb_index_poll(false);bb_index_poll(false);bb_index_poll(false); assert(count==100);
 // settled: A to Z (gba_catalog's rows, the shelf's order source)
 busy=false;bb_index_poll(false);
 for(int i=1;i<count;i++)assert(strcasecmp(entries[i-1].title,entries[i].title)<0);
 assert(gba_catalog(0,&item) && !strcmp(item.title,"Game 1901") && !strcmp(item.path,"roms/Game 1901.gba"));
 assert(!gba_catalog(count,&item) && !gba_catalog(-1,&item));
 if(reserved){
  assert(gba_library_peers_ready());
  const char *path="roms/Game 2000.gba";
  const gba_peer_filter query={.code="ONLY",.basename="game 2000",.settings=true};
  gba_peer_cursor cursor={0};
  gba_legacy_game game;
  assert(gba_library_peer(path,&query,&cursor,&game)==1 && !strcmp(game.path,path));
  assert(gba_library_peer(path,&query,&cursor,&game)==0);
  cursor=(gba_peer_cursor){0};
  const gba_peer_filter absent={.code="NONE"};
  assert(gba_library_peer(path,&absent,&cursor,&game)==0);
 }
 // more records later: appended, sorted again once settled; nothing copied twice
 available=120;busy=true;bb_index_poll(false);busy=false;bb_index_poll(false);
 assert(count==120 && copied==120 && gba_catalog(0,&item) && !strcmp(item.title,"Game 1881"));
 // A new root/explicit refresh resets once, not on each appended record.
 generation++;available=0;busy=true;bb_index_poll(false);assert(!count && !copied);
 available=1024;
 for(int i=0;i<32;i++)bb_index_poll(false);
 busy=false;bb_index_poll(false);
 gba_library_release();
 if(reserved)assert(entries==boot && capacity==GBA_BOOT_ROWS && peer_refs==boot_peers);
 busy=true;available=1400;
 for(int i=0;i<100;i++) bb_index_poll(false);
 assert(count==available && copied==available);
 /* A republish refilled the boot area: every name of the 1400 games is in it, none on the heap (they split the
  * free heap through the next game when they were strdup'd between the bookcase's big blocks). */
 if(reserved)for(int i=0;i<count;i++)
  assert(names && bb_names_owns(names,entries[i].path) && bb_names_owns(names,entries[i].title));
 /* the cover key is not stored: made from the path when the covers ask, as it was stored before */
 {bb_cover_item ci;assert(gba_cover_item(0,&ci) && ci.key==ci.made);
  char want[300];const char *stem=strrchr(entries[0].path,'/');snprintf(want,sizeof(want),"gba/%s",stem?stem+1:entries[0].path);
  *strrchr(want,'.')=0;assert(!strcmp(ci.key,want));
  assert(gba_cover_item(count-1,&ci) && !strncmp(ci.key,"gba/Game ",9) && !strchr(ci.key,'.'));}
 busy=false;bb_index_poll(false);assert(count==available && gba_library_final());
 // a partial scan (limited) still settles the list it has
 was_busy=true;scan_status=BB_INDEX_LIMITED;bb_index_poll(false);assert(count==available);scan_status=BB_INDEX_COMPLETE;
 char remote_path[PATH_LEN];
 assert(gba_remote_resolve("Game 2000",remote_path,sizeof(remote_path)));
 assert(!strcmp(remote_path,"roms/Game 2000.gba"));
 assert(!gba_remote_resolve("Game",remote_path,sizeof(remote_path)));
 assert(!gba_remote_resolve("Missing",remote_path,sizeof(remote_path)));
 // A game: the list stays (packed with its overflow strings); the index goes and comes back
 // with the same generation (bb_index content()): nothing is copied again, nothing drained.
 int kept=count;
 gba_library_release();assert(entries && count==kept);
 available=0;busy=true;assert(!bb_index_poll(false));assert(count==kept);
 available=1400;busy=false;assert(!bb_index_poll(false));assert(count==kept && copied==kept);
 generation++;available=0;busy=false;bb_index_poll(false);assert(count==0 && copied==0);
 if(reserved)assert(names && names->used==0);   /* the old list's names went with it, all at once */
 if(reserved){gba_library_boot();assert(entries==boot && capacity==GBA_BOOT_ROWS && peer_refs==boot_peers);}
 generation++;available=5000;
 for(int i=0;i<160;i++)bb_index_poll(false);
 assert(count==5000 && gba_library_peers_ready());
 gba_library_release();assert(entries==kept_rows && kept_bytes>=row_bytes(5000));
 assert(gba_catalog(4999,&item) && !strcmp(item.title,"Game 2000"));
 assert(gba_library_peer("roms/Game 2000.gba",&(gba_peer_filter){.code="ONLY"},&(gba_peer_cursor){0},&(gba_legacy_game){0})==1);
 gba_library_release();assert(entries==kept_rows);
 available=5001;bb_index_poll(false);assert(count==5001);
 gba_library_release();assert(entries==kept_rows && gba_catalog(5000,&item));
 generation++;available=0;bb_index_poll(false);assert(!kept_rows && entries==boot);
 puts("GBA incremental list, A to Z once settled, refresh, limit, remote lookup, kept through a game: PASS");
}
'''
with tempfile.TemporaryDirectory() as d:
 p=Path(d);(p/'check.c').write_text(prefix+s+main)
 subprocess.run(['cc','-I'+str(root/'app/ui'),'-I'+str(root/'include/breadbox'),'-I'+str(root/'platform/3ds'),'-I'+str(root/'systems/gba'),'-std=gnu11','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-unused-variable','-fsanitize=address,undefined',str(p/'check.c'),str(root/'app/ui/bb_names.c'),'-o',str(p/'check')],check=True)
 subprocess.run([str(p/'check')],check=True)
 subprocess.run([str(p/'check')],check=True,env={**__import__('os').environ,'BB_GBA_RESERVED':'1'})
with tempfile.TemporaryDirectory() as d:
 p=Path(d)
 subprocess.run(['cc','-I'+str(root/'app/ui'),'-I'+str(root/'include/breadbox'),'-I'+str(root/'platform/3ds'),'-I'+str(root/'systems/gba'),'-std=gnu11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-I'+str(root/'app/ui'),'-I'+str(root/'include/breadbox'),'-I'+str(root/'platform/3ds'),'-I'+str(root/'systems/gba'),str(root/'tests/gba_library/settings.c'),str(root/'systems/gba/gba_settings.c'),str(root/'app/services/bb_paths.c'),str(root/'app/ui/config_scope.c'),str(root/'app/ui/safefile.c'),'-o',str(p/'settings')],check=True)
 subprocess.run([str(p/'settings')],check=True)


with tempfile.TemporaryDirectory() as d:
 p=Path(d)
 flags=subprocess.check_output(['pkg-config','--cflags','--libs','freetype2'],text=True).split()
 subprocess.run(['cc','-I'+str(root/'app/ui'),'-I'+str(root/'include/breadbox'),'-I'+str(root/'platform/3ds'),'-I'+str(root/'systems/gba'),'-std=gnu11','-g','-Wall','-Wno-unused-function','-Wno-format-truncation','-Wno-sign-compare','-fsanitize=address,undefined','-ffunction-sections','-Wl,--gc-sections','-I'+str(root/'tests/app/host'),'-I'+str(root/'app/ui'),'-I'+str(root/'include/breadbox'),'-I'+str(root/'platform/3ds'),'-I'+str(root/'systems/gba'),'-I'+str(root/'core/deps/libretro-common/include'),'-I'+str(root/'systems/ps1'),'-DPSX3D_TEST_PRESETS="'+str(root/'assets/romfs/presets')+'"','-DPSX3D_PS1_OVERCLOCK_PRESETS',str(root/'tests/gba_library/scope.c'),str(root/'systems/ps1/clip.c'),str(root/'app/services/bb_paths.c'),str(root/'app/ui/safefile.c'),str(root/'tools/input-replay/mock-core.c'),*flags,'-lz','-lm','-o',str(p/'scope')],check=True)
 subprocess.run([str(p/'scope')],cwd=p,check=True)
