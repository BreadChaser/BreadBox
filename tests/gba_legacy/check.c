#define _GNU_SOURCE
#include "../common/sd_mkdir.h"
#include "bb_paths.h"
#include "app_policy.h"
#include "bb_slots.h"
#include "bb_state_disk.h"
#include "gba_cart.h"
#include "gba_saveid.h"
#include "gba_save_scan.h"
#include "safefile.h"
#include <assert.h>
#include <dirent.h>
#include <fcntl.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>
#include "launch_menu.h"

#define BASE APP_SD_ROOT
#define SAVES BASE "/saves/gba"
#define STATES BASE "/states/gba"
#define CONFIG BASE "/config"
static unsigned operation, fail_at, choices_seen;
static const char *directory_fault;
static bool iteration_fault;
static unsigned battery_scans;
static int version_choice;
static unsigned version_questions, battery_questions;
static const char *read_fault, *write_fault;
static int write_errno = EIO;
static bool resume_versions, quick_fault;
/* first-launch-progress-*: every question ends the launch's listing first, as sys_gba.c's do; question_figure is the
 * picture count when the latest question was asked, close_in_question answers it as HOME > Close does (-1, and the
 * next picture's aptMainLoop() says the app is closing). */
static bool questions_end_listing,close_in_question;
static unsigned question_figure,figure_count,close_figure;
static unsigned close_after_question;
static void question_asked(void)
{
 if (!questions_end_listing) return;
 gba_saveid_finish_launch();
 question_figure=figure_count;
 if (close_in_question) close_figure=figure_count+1;
 if (close_after_question) close_figure=figure_count+close_after_question;
}
bool gba_legacy_play_without_battery(void)
{
 question_asked();
 battery_questions++;
 return !close_in_question;   /* sys_gba.c: HOME > Close answers -1, "Go back" */
}
int gba_legacy_versions(time_t current, time_t older)
{
 question_asked();
 assert(older && (current || resume_versions));
 version_questions++;
 return close_in_question?-1:version_choice;
}
static bool fault(void)
{
 if (++operation!=fail_at)return false;
 errno=EIO;
 return true;
}
FILE *__real_fopen(const char *,const char *);
size_t __real_fread(void *,size_t,size_t,FILE *);
size_t __real_fwrite(const void *,size_t,size_t,FILE *);
int __real_fclose(FILE *);
int __real_rename(const char *,const char *);
DIR *__real_opendir(const char *);
struct dirent *__real_readdir(DIR *);
static DIR *broken;
/* Reads of the 0.9.4 originals ("Legacy.*"), per file: opens and bytes. */
static bool count_reads;
static struct {char path[512];unsigned opens;size_t bytes;} originals[256];
static struct {FILE *f;unsigned at;} open_originals[8];
static unsigned original_count;
static void note_open(const char *path,FILE *f)
{
 const char *slash=strrchr(path,'/');
 if (!count_reads || !f || !slash || strncmp(slash+1,"Legacy.",7)) return;
 unsigned at=0;
 while (at<original_count && strcmp(originals[at].path,path)) at++;
 if (at==original_count) {assert(at<256);snprintf(originals[original_count++].path,512,"%s",path);}
 originals[at].opens++;
 for (unsigned i=0;i<8;i++) if (!open_originals[i].f) {open_originals[i].f=f;open_originals[i].at=at;return;}
 assert(!"too many originals open");
}
static void note_read(FILE *f,size_t bytes)
{
 for (unsigned i=0;i<8;i++) if (open_originals[i].f==f) originals[open_originals[i].at].bytes+=bytes;
}
static void note_close(FILE *f){for (unsigned i=0;i<8;i++) if (open_originals[i].f==f) open_originals[i].f=NULL;}
/* first-launch: every name operation on the card (each one walks the folder on the 3DS SD card) in order.
 * Reads and writes of an open file are not name operations; a close of a written file is (its folder entry). */
static bool trace_ops;
static unsigned op_count;
static char op_log[256][160];
static struct {FILE *f;char path[512];} written[8];
static void note_op(const char *kind,const char *path)
{
 if (!trace_ops) return;
 const char *root=strstr(path,"/saves/")?strstr(path,"/saves/"):strstr(path,"/config")?strstr(path,"/config"):
  strstr(path,"/states/")?strstr(path,"/states/"):path;
 if (op_count<256) snprintf(op_log[op_count],sizeof(op_log[0]),"%s %s",kind,root);
 op_count++;
}
int __real_stat(const char *,struct stat *);
int __real_remove(const char *);
int __wrap_stat(const char *path,struct stat *st){note_op("stat",path);return __real_stat(path,st);}
int __wrap_mkdir(const char *path,mode_t mode){note_op("mkdir",path);return test_sd_mkdir(path,mode);}
int __wrap_remove(const char *path){note_op("remove",path);return __real_remove(path);}
FILE *__wrap_fopen(const char *path,const char *mode)
{
 note_op(mode[0]=='r'?"open-read":"open-write",path);
 if(fault() || (read_fault && mode[0]=='r' && !strcmp(path,read_fault)) ||
    (quick_fault && mode[0]=='r' && !strcmp(path,STATES "/Legacy.state12")) ||
    (write_fault && mode[0]=='w' && strstr(path,write_fault))) {errno=write_fault && strstr(path,write_fault)?write_errno:EIO;return NULL;}
 FILE *f=__real_fopen(path,mode);
 if (mode[0]=='r') note_open(path,f);
 else if (f && trace_ops) for (unsigned i=0;i<8;i++) if (!written[i].f) {written[i].f=f;snprintf(written[i].path,512,"%s",path);break;}
 return f;
}
size_t __wrap_fread(void *p,size_t s,size_t n,FILE *f){if(fault())return 0;size_t got=__real_fread(p,s,n,f);note_read(f,got*s);return got;}
size_t __wrap_fwrite(const void *p,size_t s,size_t n,FILE *f){return fault()?0:__real_fwrite(p,s,n,f);}
int __wrap_fclose(FILE *f)
{
 for (unsigned i=0;i<8;i++) if (written[i].f==f) {note_op("close-written",written[i].path);written[i].f=NULL;}
 note_close(f);bool fail=fault();int rc=__real_fclose(f);if(fail)errno=EIO;return fail?EOF:rc;
}
/* rename() here replaces an existing target, as libctru's does on the 3DS (archive_rename: delete, rename again);
 * safe_publish_fresh's rename that never replaces is link() + unlink() on a host. */
int __wrap_rename(const char *from,const char *to){note_op("rename",from);return fault()?-1:__real_rename(from,to);}
int __real_link(const char *,const char *);
int __wrap_link(const char *from,const char *to){note_op("rename",from);return fault()?-1:__real_link(from,to);}
DIR *__wrap_opendir(const char *path)
{
 note_op("list",path);
 if(!strcmp(path,SAVES))battery_scans++;
 if (directory_fault && !strcmp(directory_fault,path)) {
  if (!iteration_fault){errno=EACCES;return NULL;}
  return broken=__real_opendir(path);
 }
 return __real_opendir(path);
}
struct dirent *__wrap_readdir(DIR *dir)
{
 if (broken && broken==dir){broken=NULL;errno=EIO;return NULL;}
 return __real_readdir(dir);
}
/* Library cartridges with the same game code, none with a remembered identity. */
static unsigned peers, peer_reads, peer_checks, progress_calls, progress_done, progress_total, close_at;
static unsigned unrelated_peers, unrelated_headers;
static int choose_answer = 1;
static bool remembered[64];
int gba_legacy_library(const char *path,unsigned row,gba_legacy_game *game)
{
 (void)path;
 if (row>=peers+unrelated_peers) return 0;
 snprintf(game->path,sizeof(game->path),"peer%u.gba",row);
 snprintf(game->title,sizeof(game->title),"Hack %u",row);
 memcpy(game->code,row<peers?"TEST":"OTHR",5);
 return 1;
}
/* launch-card: each progress call draws the launch's loading card over the menu backdrop, as gba.c's prepare_progress does. */
static bool draw_cards;
/* first-launch-progress: the launch's own figure (gba_launch_progress.c), as gba_cart_launch.c routes these on the 3DS */
static bool forward_progress;
bool gba_legacy_progress(unsigned done,unsigned total)
{
 if (forward_progress) return gba_launch_progress_peers(done,total);
 assert(done<=total && done>=progress_done);
 if (draw_cards) launch_card_frame();
 progress_calls++;progress_done=done;progress_total=total;
 return !close_at || done<close_at;
}
/* The family copy draws the loading card between files; a close stops it (the White waited 117 s on one frozen frame).
 * Frames before the import plan is written belong to listing the old family; copy_calls counts the copy's. */
static unsigned copy_calls, copy_close_at, list_calls, list_close_at;
static bool plan_written(void)
{
 DIR *dir=__real_opendir(SAVES);
 bool found=false;
 for (struct dirent *e;dir && !found && (e=__real_readdir(dir));) {
  size_t n=strlen(e->d_name);
  found=n>12 && !strcmp(e->d_name+n-12,".import-plan");
 }
 if (dir) closedir(dir);
 return found;
}
bool gba_legacy_copy_progress(unsigned done,unsigned total)
{
 if (forward_progress) return gba_launch_progress_copy(done,total);
 assert(done<total);
 if (draw_cards) launch_card_frame();
 if (!plan_written()) {list_calls++;return !list_close_at || list_calls<list_close_at;}
 copy_calls++;
 return !copy_close_at || copy_calls<copy_close_at;
}
int gba_legacy_choose(const char *game,const char *other,bool damaged)
{
 question_asked();
 assert(!strcmp(game,"Legacy") && (damaged || (peers && *other)));
 choices_seen++;
 return close_in_question?-1:choose_answer;
}
static gba_cart_id cart={.size=32768};
bool gba_cart_identify(const char *path,gba_cart_id *out)
{
 *out=cart;
 if (!strncmp(path,"peer",4)) {
  /* peer0 genuinely shared 0.9.4's save (same CRC, other contents); the rest are other games */
  bool sharer=!strcmp(path,"peer0.gba");
  peer_reads++;
  out->digest[1]^=1;
  if (!sharer) {out->crc^=1;out->sample^=1;}
 }
 return true;
}
bool gba_cart_identify_cancel(const char *path,gba_cart_id *out,bool (*cancel)(void *),void *arg)
{
 return (!cancel || !cancel(arg)) && gba_cart_identify(path,out);
}

static unsigned peer_index(const char *path){return (unsigned)strtoul(path+4,NULL,10);}
int gba_cart_menu_check(const char *path,gba_cart_id *out,bool launch)
{(void)launch;return gba_cart_identify(path,out);}
bool gba_cart_cached_for_launch(const char *path,gba_cart_id *out)
{
 if (strncmp(path,"peer",4)) return gba_cart_identify(path,out);
 peer_checks++;
 if (!remembered[peer_index(path)]) return false;
 bool ok=gba_cart_identify(path,out);
 peer_reads--;   /* a remembered identity is not a full read */
 return ok;
}
bool gba_cart_cached(const char *path,gba_cart_id *out){return gba_cart_identify(path,out);}
/* This fixture's cartridges are ordinary games (full Nintendo header); hacks are covered in tests/gba_identity. */
bool gba_cart_loose_header(const unsigned char header[192]){(void)header;return false;}
bool gba_cart_catalog_header(const char *path,unsigned char header[192])
{
 if (!strncmp(path,"peer",4) && peer_index(path)>=peers) unrelated_headers++;
 return gba_cart_header(path,header);
}
bool gba_cart_header(const char *path,unsigned char header[192]){(void)path;memcpy(header,cart.header,192);return true;}
bool gba_cart_too_large(const char *path){(void)path;return false;}
bool gba_cart_identify_peer(const char *path,gba_cart_id *out){return gba_cart_identify(path,out);}
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
/* The folder build's proofs sample the ROM again: this fake card's ROM is the fake identity's. */
bool gba_cart_sample_matches(const char *path,const gba_cart_id *expected)
{gba_cart_id id;return gba_cart_identify(path,&id) && !memcmp(id.digest,expected->digest,sizeof id.digest);}
#endif
void gba_cart_remember(const char *path,const gba_cart_id *id){(void)id;if(!strncmp(path,"peer",4))remembered[peer_index(path)]=true;}
static void file(const char *path,const void *data,size_t n)
{
 FILE *f=fopen(path,"wb");assert(f && fwrite(data,1,n,f)==n && !fclose(f));
}
static const char bytes[]="original player bytes";
typedef struct {bb_state_header head; unsigned char payload[4];unsigned char digest[GBA_DIGEST_BYTES];} state;
static state old_state;
static void paths(char out[512],const char *dir,const char *name,const char *suffix)
{
 assert(snprintf(out,512,"%s/%s%s",dir,name,suffix)<512);
}
static void sibling(const char *id,const char *dir,const char *suffix,bool postcard)
{
 char old[512],next[512];paths(old,dir,"Legacy",suffix);paths(next,dir,id?id:"unused",suffix);
 if (!id) {
  if (postcard)file(old,&old_state,offsetof(state,digest));
  else file(old,bytes,sizeof(bytes));
  return;
 }
 assert(safe_verify(old,postcard?(void *)&old_state:(void *)bytes,postcard?offsetof(state,digest):sizeof(bytes)));
 if (postcard) {
  state upgraded=old_state;upgraded.head.version=2;memcpy(upgraded.digest,cart.digest,sizeof(upgraded.digest));
  assert(safe_verify(next,&upgraded,sizeof(upgraded)));
 } else assert(safe_verify(next,bytes,sizeof(bytes)));
}
static void fixture(const char *id,bool whole)
{
 const char *const recovery[]={"",".bak",".tmp"};
 for (unsigned i=0;i<3;i++) {
  char suffix[64];
  snprintf(suffix,sizeof(suffix),".sav%s",recovery[i]);sibling(id,SAVES,suffix,false);
  snprintf(suffix,sizeof(suffix),".rtc%s",recovery[i]);sibling(id,SAVES,suffix,false);
  if (whole) {
   for (unsigned slot=0;slot<=BB_SLOT_LAST;slot++) {
    snprintf(suffix,sizeof(suffix),".state%u%s",slot,recovery[i]);sibling(id,STATES,suffix,true);
    snprintf(suffix,sizeof(suffix),".state%u.thm%s",slot,recovery[i]);sibling(id,STATES,suffix,false);
    snprintf(suffix,sizeof(suffix),".state%u.time%s",slot,recovery[i]);sibling(id,STATES,suffix,false);
   }
   snprintf(suffix,sizeof(suffix),".ini%s",recovery[i]);sibling(id,CONFIG,suffix,false);
  }
 }
}
static void setup(void)
{
 assert(!__real_mkdir("sdmc:",0700));
 const char *dirs[]={"sdmc:/3ds",BASE,BASE "/saves",SAVES,BASE "/states",STATES,CONFIG};
 for(unsigned i=0;i<sizeof(dirs)/sizeof(*dirs);i++)assert(!mkdir(dirs[i],0700));
}
/* listed-*: each launch with the launch's folder listing and its lookup shortcut, as the 3DS makes them
 * (gba_saveid_resolve); every write, park and check of a written name still asks the card. */
static bool listed_launches;
static bool launch(const char *path,char id[GBA_ID_LEN])
{
 if (listed_launches) {gba_save_scan_begin();safe_startup_probe(gba_save_scan_absent);}   /* the launch's own lookups only */
 bool ok=gba_saveid_open(path,id);
 if (listed_launches) {safe_startup_probe(NULL);gba_save_scan_end();}
 return ok;
}
static void test(unsigned failure,bool whole)
{
 setup();fixture(NULL,whole);
 char id[GBA_ID_LEN];
 unsigned char digest[GBA_DIGEST_BYTES];
 operation=0;fail_at=failure;
 bool opened=launch("Legacy.gba",id);
 fail_at=0;
 if (!opened)assert(!gba_legacy_complete(id));
 if (failure) {
  assert(safe_verify(SAVES "/Legacy.sav",bytes,sizeof(bytes)));
  assert(launch("Legacy.gba",id));
 } else assert(opened);
 assert(!choices_seen);
 assert(gba_saveid_owner(id,digest) && !memcmp(digest,cart.digest,sizeof(digest)));
 fixture(id,whole);
 gba_saveid_close();
 assert(launch("Moved.gba",id));
 fixture(id,whole);
}
static void downgrade(void)
{
 static const char newer[] = "progress in the newer app", older[] = "progress made after downgrade";
 char id[GBA_ID_LEN], active[GBA_ID_LEN], origin[512], fork[512];
 setup();
 fixture(NULL, false);
 assert(gba_saveid_open("Legacy.gba", id));
 paths(origin, SAVES, id, ".sav");
 file(origin, newer, sizeof(newer));
 gba_saveid_close();
 file(SAVES "/Legacy.sav", older, sizeof(older));
 version_choice = -1;
 assert(gba_saveid_open("Legacy.gba", active) && !strcmp(id, active) && version_questions == 1);
 assert(safe_verify(origin, newer, sizeof(newer)));
 gba_saveid_close();
 version_choice = 1;
 assert(gba_saveid_open("Legacy.gba", active) && strcmp(id, active) && version_questions == 2);
 paths(fork, SAVES, active, ".sav");
 assert(safe_verify(fork, older, sizeof(older)) && safe_verify(origin, newer, sizeof(newer)));
 assert(safe_verify(SAVES "/Legacy.sav", older, sizeof(older)));
 gba_saveid_close();
 char preview[GBA_ID_LEN], receipt[512];
 paths(receipt, SAVES, id, ".imported");
 read_fault = receipt;
 gba_saveid_continue_key(&cart, preview);
 assert(!strcmp(preview,active)); /* same digest: retain the checked launch choice */
 gba_cart_id other=cart;
 other.digest[0]^=1;
 gba_saveid_continue_key(&other, preview);
 assert(strcmp(preview,active));
 read_fault = NULL;
 assert(gba_saveid_open("Legacy.gba", id) && !strcmp(id, active) && version_questions == 2);
 assert(safe_verify(fork, older, sizeof(older)));
 static const char next[] = "one more session in the older app";
 file(SAVES "/Legacy.sav", next, sizeof(next));
 gba_saveid_close();
 version_choice = 0;
 assert(gba_saveid_open("Legacy.gba", id) && !strcmp(id, active) && version_questions == 3);
 assert(safe_verify(fork, older, sizeof(older)) && safe_verify(origin,newer,sizeof(newer)));
 assert(safe_verify(SAVES "/Legacy.sav",next,sizeof(next)));
 gba_saveid_close();
 assert(gba_saveid_open("Legacy.gba", id) && !strcmp(id, active) && version_questions == 3);
}

static void first_downgrade(void)
{
 char id[GBA_ID_LEN], active[GBA_ID_LEN], current[512], earlier[512];
 static const char newer[] = "progress made before using the older app";
 static const char older[] = "first save from the older app";
 setup();
 assert(gba_saveid_open("Legacy.gba",id) && gba_legacy_complete(id));
 paths(current,SAVES,id,".sav");
 file(current,newer,sizeof(newer));
 gba_saveid_close();
 file(SAVES "/Legacy.sav",older,sizeof(older));
 version_choice=1;
 assert(gba_saveid_open("Legacy.gba",active) && strcmp(id,active) && version_questions==1);
 paths(earlier,SAVES,active,".sav");
 assert(safe_verify(earlier,older,sizeof(older)));
 assert(safe_verify(current,newer,sizeof(newer)));
 assert(safe_verify(SAVES "/Legacy.sav",older,sizeof(older)));
 gba_saveid_close();
 assert(gba_saveid_open("Legacy.gba",id) && !strcmp(id,active) && version_questions==1);
}

static void incomplete(void)
{
 char id[GBA_ID_LEN], path[512];
 setup(); fixture(NULL, true);
 read_fault = SAVES "/Legacy.sav";
 quick_fault = true;
 assert(gba_saveid_open("Legacy.gba", id) && battery_questions == 1 && !gba_legacy_complete(id));
 paths(path,STATES,id,".state14");
 assert(safe_name(path,NULL)==SAFE_NAME_PRESENT);
 paths(path,SAVES,id,".sav");
 assert(safe_name(path,NULL)==SAFE_NAME_ABSENT);
 gba_saveid_close();
 read_fault = NULL;
 /* The battery copies now; an unreadable postcard (slot 12) still asks. */
 assert(gba_saveid_open("Legacy.gba", id) && battery_questions == 2 && !gba_legacy_complete(id));
 assert(safe_verify(path,bytes,sizeof(bytes)));
 gba_saveid_close();
 quick_fault = false;
 assert(gba_saveid_open("Legacy.gba", id) && gba_legacy_complete(id));
 fixture(id, true);
}

static void interrupted(void)
{
 char id[GBA_ID_LEN], active[GBA_ID_LEN], old[512], fork[512];
 static const char changed[] = "different progress after the interrupted import";
 setup(); fixture(NULL, false);
 write_fault = ".rtc.import-copy.tmp";
 assert(gba_saveid_open("Legacy.gba", id) && !gba_legacy_complete(id));
 paths(old,SAVES,id,".sav");
 assert(safe_verify(old,bytes,sizeof(bytes)));
 gba_saveid_close();
 write_fault = NULL;
 file(SAVES "/Legacy.sav", changed, sizeof(changed));
 version_choice = 1;
 resume_versions = true;
 assert(gba_saveid_open("Legacy.gba", active) && version_questions == 1 && strcmp(active,id));
 paths(fork,SAVES,active,".sav");
 assert(safe_verify(fork,changed,sizeof(changed)) && safe_verify(old,bytes,sizeof(bytes)));
 assert(safe_verify(SAVES "/Legacy.sav",changed,sizeof(changed)) && gba_legacy_complete(id));
}

/* first-launch*: a first launch as the 3DS makes it (gba_saveid_resolve): the launch's listing of the save folders,
 * then the owner choice, the old-save import and the ROM owner record. Each name operation on the 3DS SD card walks
 * its folder (0.05-0.19 s each with the owner's 138 files in saves/gba), so the count is the launch's wait. */
typedef struct {const char *kind,*suffix;} card_op;
/* A game with no old saves: four records are written, each staged, read back and renamed into place. */
static const card_op fresh_ops[]={
 {"list","/saves/gba"},                       /* the launch's listing: absent names below are answered from it */
 {"open-write",".owner.import-copy.tmp"},{"close-written",".owner.import-copy.tmp"},   /* owner record: write */
 {"open-read",".owner.import-copy.tmp"},{"rename",".owner.import-copy.tmp"},   /* its stage, read it back, rename */
 {"list","/states/gba"},{"list","/config"},{"list","/games/gba"},{"list","/cheats/gba"},   /* where 0.9.4 saves are */
 {"open-write",".imported.import-copy.tmp"},{"close-written",".imported.import-copy.tmp"},   /* "imported" receipt */
 {"open-read",".imported.import-copy.tmp"},{"rename",".imported.import-copy.tmp"},
 {"open-write",".rom-owner.import-copy.tmp"},{"close-written",".rom-owner.import-copy.tmp"},   /* which cartridge */
 {"open-read",".rom-owner.import-copy.tmp"},{"rename",".rom-owner.import-copy.tmp"},   /* this path held */
};
/* One 0.9.4 settings file by the game's name (the White timing fixture): its claim, the import plan (on the card
 * before the copy), the one read of the original, the copy, then the receipts as above. */
static const card_op settings_ops[]={
 {"list","/saves/gba"},
 {"open-write",".owner.import-copy.tmp"},{"close-written",".owner.import-copy.tmp"},
 {"open-read",".owner.import-copy.tmp"},{"rename",".owner.import-copy.tmp"},
 {"list","/states/gba"},{"list","/config"},{"list","/games/gba"},{"list","/cheats/gba"},
 {"stat","/Legacy.id"},{"stat","/Legacy.id.bak"},{"stat","/Legacy.id.tmp"},   /* 0.9.4's .id by the ROM's name: on the card */
 {"open-write",".legacy-claim.import-copy.tmp"},{"close-written",".legacy-claim.import-copy.tmp"},
 {"open-read",".legacy-claim.import-copy.tmp"},{"rename",".legacy-claim.import-copy.tmp"},
 {"stat","/config/Legacy.ini"},   /* host only: on the 3DS the size comes from the listing (stat_source) */
 {"open-write",".import-plan.import-copy.tmp"},{"close-written",".import-plan.import-copy.tmp"},
 {"open-read",".import-plan.import-copy.tmp"},{"rename",".import-plan.import-copy.tmp"},
 {"open-read","/config/Legacy.ini"},   /* the original, read once */
 {"open-write",".ini.import-copy.tmp"},{"close-written",".ini.import-copy.tmp"},
 {"open-read",".ini.import-copy.tmp"},{"rename",".ini.import-copy.tmp"},
 {"open-write",".imported.import-copy.tmp"},{"close-written",".imported.import-copy.tmp"},
 {"open-read",".imported.import-copy.tmp"},{"rename",".imported.import-copy.tmp"},
 {"open-write",".rom-owner.import-copy.tmp"},{"close-written",".rom-owner.import-copy.tmp"},
 {"open-read",".rom-owner.import-copy.tmp"},{"rename",".rom-owner.import-copy.tmp"},
};
static bool op_seen(const char *kind,const char *suffix)
{
 for (unsigned i=0;i<op_count && i<256;i++) {
  size_t k=strlen(kind),n=strlen(op_log[i]),m=strlen(suffix);
  if (!strncmp(op_log[i],kind,k) && op_log[i][k]==' ' && n>=m && !strcmp(op_log[i]+n-m,suffix)) return true;
 }
 return false;
}
static void expect_ops(const card_op *want,unsigned count)
{
 for (unsigned i=0;i<op_count && i<256;i++) printf("%2u %s\n",i+1,op_log[i]);
 assert(op_count==count);
 for (unsigned i=0;i<count;i++) {
  size_t k=strlen(want[i].kind),n=strlen(op_log[i]),m=strlen(want[i].suffix);
  if (strncmp(op_log[i],want[i].kind,k) || op_log[i][k]!=' ' || n<m || strcmp(op_log[i]+n-m,want[i].suffix)) {
   fprintf(stderr,"operation %u: %s, expected %s *%s\n",i+1,op_log[i],want[i].kind,want[i].suffix);
   assert(0);
  }
 }
}
/* The player data a launch leaves: every file under the app folder but the cache, by name, size and hash. */
static unsigned card_files;
static char card[64][600];
static int card_order(const void *a,const void *b){return strcmp(a,b);}
static void card_walk(const char *dir,const char *rel)
{
 DIR *d=__real_opendir(dir);assert(d);
 for (struct dirent *e;(e=__real_readdir(d));) {
  if (e->d_name[0]=='.' || !strcmp(e->d_name,BBP_CACHE_NAME) || !strncmp(e->d_name,"Other ",6)) continue;
  char path[1024],name[512];struct stat st;
  snprintf(path,sizeof(path),"%s/%s",dir,e->d_name);snprintf(name,sizeof(name),"%s/%s",rel,e->d_name);
  assert(!__real_stat(path,&st));
  if (S_ISDIR(st.st_mode)) {card_walk(path,name);continue;}
  FILE *f=__real_fopen(path,"rb");assert(f);
  /* FNV-1a, not CRC-32: these records end in their own CRC, which gives every one the same CRC-32 */
  unsigned char data[4096];unsigned long long hash=14695981039346656037ull;
  for (size_t got;(got=__real_fread(data,1,sizeof(data),f))>0;)
   for (size_t i=0;i<got;i++) hash=(hash^data[i])*1099511628211ull;
  __real_fclose(f);
  assert(card_files<64);
  snprintf(card[card_files++],sizeof(card[0]),"%s %lld %016llx",name,(long long)st.st_size,hash);
 }
 closedir(d);
}
static void expect_card(const char *const *want,unsigned count)
{
 card_files=0;card_walk(BASE,"");
 qsort(card,card_files,sizeof(card[0]),card_order);
 for (unsigned i=0;i<card_files;i++) printf("card %s\n",card[i]);
 assert(card_files==count);
 for (unsigned i=0;i<count;i++) if (strcmp(card[i],want[i])) {fprintf(stderr,"card: %s, expected %s\n",card[i],want[i]);assert(0);}
}
#include "first_launch_card.h"   /* the bytes the reference build wrote for these two launches */
static void owner_bytes(unsigned char out[GBA_DIGEST_BYTES+4])
{
 memcpy(out,cart.digest,GBA_DIGEST_BYTES);
 uint32_t crc=crc32(0,cart.digest,GBA_DIGEST_BYTES);memcpy(out+GBA_DIGEST_BYTES,&crc,4);
}
static void read_back(const char *path,const void *data,size_t n){assert(safe_verify(path,data,n));}
static void first_launch(const char *variant)
{
 setup();
 const char *more[]={BASE "/games",BASE "/games/gba",BASE "/cheats",BASE "/cheats/gba"};
 for (unsigned i=0;i<4;i++) assert(!mkdir(more[i],0700));
 for (unsigned i=0;i<138;i++) {   /* the owner's saves/gba holds 138 files of other games */
  char other[512];snprintf(other,sizeof(other),SAVES "/Other %03u.sav",i);file(other,bytes,sizeof(bytes));
 }
 char id[GBA_ID_LEN],key[GBA_ID_LEN],owner[512],stage[520];
 gba_saveid_key(&cart,key);
 snprintf(owner,sizeof(owner),SAVES "/%s.owner",key);snprintf(stage,sizeof(stage),"%s.tmp",owner);
 static const char settings[]="screen_size=1\n";
 const bool with_settings=!strcmp(variant,"-settings") || !strcmp(variant,"-damaged-claim");
 if (with_settings) {
  file(CONFIG "/Legacy.ini",settings,sizeof(settings)-1);
  struct timespec t[2]={{.tv_sec=1700000000},{.tv_sec=1700000000}};   /* the receipts keep its SD time */
  assert(!utimensat(AT_FDCWD,CONFIG "/Legacy.ini",t,0));
 }
 listed_launches=true;
 if (!strcmp(variant,"") || !strcmp(variant,"-settings")) {
  gba_save_scan_begin();
  trace_ops=true;op_count=0;
  assert(gba_saveid_open("Legacy.gba",id));
  trace_ops=false;
  gba_save_scan_end();
  printf("first launch%s: %u name operations\n",variant,op_count);
  assert(gba_legacy_complete(id) && !choices_seen && !battery_questions);
  if (with_settings) {
   char copy[512];paths(copy,CONFIG,id,".ini");read_back(copy,settings,sizeof(settings)-1);
   expect_card(settings_card,sizeof(settings_card)/sizeof(*settings_card));
   expect_ops(settings_ops,sizeof(settings_ops)/sizeof(*settings_ops));
  } else {
   expect_card(fresh_card,sizeof(fresh_card)/sizeof(*fresh_card));
   expect_ops(fresh_ops,sizeof(fresh_ops)/sizeof(*fresh_ops));
  }
 } else if (!strcmp(variant,"-leftover-owner")) {
  /* A first owner write cut before its rename left a good .owner.tmp: the listing shows it, so the launch reads it
   * (the per-name path) and never writes the stage over it. */
  unsigned char record[GBA_DIGEST_BYTES+4];owner_bytes(record);file(stage,record,sizeof(record));
  gba_save_scan_begin();trace_ops=true;op_count=0;
  assert(gba_saveid_open("Legacy.gba",id));
  trace_ops=false;gba_save_scan_end();
  assert(op_seen("open-read",".owner") && !op_seen("open-write",".owner.tmp"));
  read_back(stage,record,sizeof(record));
  assert(gba_legacy_complete(id));
 } else if (!strcmp(variant,"-damaged-owner-tmp")) {
  /* A first owner write cut off by a power cut (0.9.4, or this app before its private stage) left only a damaged
   * .owner.tmp: trunk refused every later launch of the game. It is set aside byte for byte (.tmp.bad), never
   * written over, and the record is written again. */
  char parked[530];snprintf(parked,sizeof(parked),"%s.bad",stage);
  file(stage,"cut",3);
  gba_save_scan_begin();trace_ops=true;op_count=0;
  assert(gba_saveid_open("Legacy.gba",id));
  trace_ops=false;gba_save_scan_end();
  assert(op_seen("open-read",".owner.tmp"));
  read_back(parked,"cut",3);
  unsigned char record[GBA_DIGEST_BYTES+4];owner_bytes(record);read_back(owner,record,sizeof(record));
  assert(gba_legacy_complete(id));
 } else if (!strcmp(variant,"-damaged-owner")) {
  /* A damaged owner record itself (not a cut first write) is never set aside or written over: refused as before. */
  file(owner,"cut",3);
  assert(!launch("Legacy.gba",id));
  read_back(owner,"cut",3);
  char parked[530];snprintf(parked,sizeof(parked),"%s.bad",stage);
  assert(safe_name(parked,NULL)==SAFE_NAME_ABSENT && safe_name(stage,NULL)==SAFE_NAME_ABSENT);
 } else if (!strcmp(variant,"-profile")) {
  /* A 0.9.4 control profile under the game's name: its copy's name comes from the player's file, so it is looked
   * up on the card, not answered from the listing (gba_save_scan_absent's rule). */
  static const char pad[]="a=1\n";
  file(BASE "/games/gba/Legacy-pad.ini",pad,sizeof(pad));
  gba_save_scan_begin();trace_ops=true;op_count=0;
  assert(gba_saveid_open("Legacy.gba",id));
  trace_ops=false;gba_save_scan_end();
  char copy[512];paths(copy,BASE "/games/gba",id,"-pad.ini");
  assert(op_seen("stat","-pad.ini") && safe_verify(copy,pad,sizeof(pad)) && gba_legacy_complete(id));
 } else if (!strcmp(variant,"-cut-stage")) {
  /* A power cut inside the first owner or ROM-owner write leaves its private stage, never the record's .tmp: the
   * next launch takes the listing's path as on a clean card and writes both records. */
  char cut[560];snprintf(cut,sizeof(cut),"%s.import-copy.tmp",owner);
  file(cut,"cu",2);
  file(SAVES "/154d073443e75d9c.rom-owner.import-copy.tmp","cu",2);
  assert(launch("Legacy.gba",id) && gba_legacy_complete(id));
  unsigned char record[GBA_DIGEST_BYTES+4];owner_bytes(record);read_back(owner,record,sizeof(record));
  long size=0;assert(safe_name(SAVES "/154d073443e75d9c.rom-owner",&size)==SAFE_NAME_PRESENT && size==752);
 } else if (!strcmp(variant,"-appears")) {
  /* A record that appears after the listing (another writer) is never replaced: the rename refuses and the
   * launch stops; with a rename that replaces (as rename() does on the 3DS) the other bytes were lost. */
  gba_save_scan_begin();
  assert(gba_save_scan_absent(owner));   /* the listing is taken now */
  file(owner,"another writer's record",24);
  assert(!gba_saveid_open("Legacy.gba",id));
  gba_save_scan_end();
  read_back(owner,"another writer's record",24);
 } else if (!strcmp(variant,"-name-rule")) {
  /* Only names this app makes from ids and hashes are answered from the listing; a non-ASCII letter (FAT matches
   * it in any case), a '~' (an 8.3 alias), a space (a player's name) and the 0.9.4 .id by the ROM's name go to the card. */
  gba_save_scan_begin();
  assert(gba_save_scan_absent(owner) && gba_save_scan_absent(SAVES "/14016dde76fd91e5.rom-owner"));
  assert(!gba_save_scan_absent(SAVES "/Pok\xc3\xa9mon.id") && !gba_save_scan_absent(SAVES "/POKEMO~1.ID"));
  assert(!gba_save_scan_absent(SAVES "/Legacy Game.id"));
  gba_save_scan_end();
 } else if (!strcmp(variant,"-leftover-imported")) {
  /* The "imported" receipt survives only as its recovery copy (.tmp): the listing shows it, the receipt is read
   * from it and nothing is imported again. */
  assert(launch("Legacy.gba",id) && gba_legacy_complete(id));
  gba_saveid_close();
  char receipt[512],spare[512],plan[512];
  paths(receipt,SAVES,id,".imported");paths(spare,SAVES,id,".imported.tmp");paths(plan,SAVES,id,".import-plan");
  assert(!__real_rename(receipt,spare));
  gba_save_scan_begin();trace_ops=true;op_count=0;
  assert(gba_saveid_open("Legacy.gba",id));
  trace_ops=false;gba_save_scan_end();
  assert(op_seen("open-read",".imported.tmp") && !op_seen("open-write",".import-plan.import-copy.tmp"));
  assert(safe_name(plan,NULL)==SAFE_NAME_ABSENT && safe_name(spare,NULL)==SAFE_NAME_PRESENT);
 } else if (!strcmp(variant,"-damaged-claim")) {
  /* A damaged claim under the old settings' name: listed, so read per name; the player is asked, the damaged
   * claim is parked as .bad byte for byte and a good claim takes its place. */
  char claim[512],parked[520];
  uint32_t hash=crc32(0,(const unsigned char *)"legacy",6);
  snprintf(claim,sizeof(claim),SAVES "/%08lx.legacy-claim",(unsigned long)hash);
  snprintf(parked,sizeof(parked),"%s.bad",claim);
  file(claim,"damaged",7);
  assert(launch("Legacy.gba",id) && choices_seen==1 && gba_legacy_complete(id));
  read_back(parked,"damaged",7);
  long size=0;assert(safe_name(claim,&size)==SAFE_NAME_PRESENT && size>7);
 } else if (!strcmp(variant,"-listing-fails") || !strcmp(variant,"-overflow")) {
  /* A listing that fails part way, or one too large for its 256 KB, answers nothing: every name is checked on
   * the card as before (the owner record is opened, its recovery names read). */
  const bool overflow=!strcmp(variant,"-overflow");
  if (overflow) for (unsigned i=0;i<1500;i++) {
   char name[512];
   snprintf(name,sizeof(name),SAVES "/Other %04u %0180u.sav",i,0u);
   FILE *f=__real_fopen(name,"wb");assert(f);__real_fclose(f);
  } else {directory_fault=SAVES;iteration_fault=true;}
  gba_save_scan_begin();trace_ops=true;op_count=0;
  assert(gba_saveid_open("Legacy.gba",id));
  trace_ops=false;gba_save_scan_end();
  directory_fault=NULL;
  assert(op_seen("open-read",".owner") && op_seen("stat",".owner.tmp"));
  if (overflow) assert(gba_legacy_complete(id) && !battery_questions);
  else assert(battery_questions==1);   /* an unreadable folder may hide old saves: asked, as before */
  unsigned char record[GBA_DIGEST_BYTES+4];owner_bytes(record);read_back(owner,record,sizeof(record));
 } else if (!strcmp(variant,"-close")) {
  /* Close during the copy with the listing: stops after the third file; the next launch finishes the copy. */
  fixture(NULL,true);
  copy_calls=0;copy_close_at=3;
  assert(!launch("Legacy.gba",id) && copy_calls==3 && !gba_legacy_complete(id));
  assert(safe_verify(SAVES "/Legacy.sav",bytes,sizeof(bytes)));
  copy_close_at=0;
  assert(launch("Legacy.gba",id) && gba_legacy_complete(id) && !choices_seen && !battery_questions);
  fixture(id,true);
 } else assert(!"unknown first-launch variant");
}

/* The "Preparing" figure of a whole first launch (cartridge check, then every bookkeeping step), drawn as gba.c draws
 * it: it never goes back, and its only 100% is the last picture before the core starts. close_after: Close/HOME
 * answers at that bookkeeping picture (0: never). Returns whether the launch went through. */
static unsigned figures[1024];
static bool record_figure(unsigned at,unsigned total)
{
 assert(total==GBA_STEP_DONE && figure_count<1024);
 figures[figure_count++]=at;
 return !close_figure || figure_count<close_figure;
}
static unsigned check_figures;
static bool progress_launch(unsigned close_after,char id[GBA_ID_LEN])
{
 forward_progress=true;figure_count=0;
 gba_launch_progress_begin(record_figure);
 for (unsigned mib=0;mib<=8;mib++) assert(gba_launch_progress_check(mib<<20,8u<<20));   /* the cartridge check */
 check_figures=figure_count;
 close_figure=close_after?check_figures+close_after:0;
 gba_save_scan_begin();
 bool ok=gba_saveid_open("Legacy.gba",id);
 gba_save_scan_end();
 gba_launch_progress_end();
 close_figure=0;forward_progress=false;
 for (unsigned i=1;i<figure_count;i++) assert(figures[i]>=figures[i-1]);
 for (unsigned i=0;i+1<figure_count;i++) assert(figures[i]<GBA_STEP_DONE);
 assert(figures[check_figures-1]==GBA_STEP_CHECKED);
 if (ok) assert(figures[figure_count-1]==GBA_STEP_DONE);
 return ok;
}
static void first_launch_progress(const char *arg)
{
 if (!strncmp(arg,"question",8)) {
  /* The 0.9.4 save is shared with another library cartridge: the player is asked mid-way, then the whole family is
   * copied. After the answer every copied file still draws the card and answers Close/HOME (a question ended the
   * figure once: the copy ran on a frozen screen that HOME and Close could not reach). */
  setup();fixture(NULL,true);
  char id[GBA_ID_LEN],full[GBA_ID_LEN],battery[512];
  gba_saveid_header(cart.header,cart.crc,full);
  paths(battery,SAVES,full,".sav");file(battery,bytes,sizeof(bytes));
  peers=10;questions_end_listing=true;
  if (!strcmp(arg,"question")) {
   assert(progress_launch(0,id) && choices_seen==1 && gba_legacy_complete(id));
   printf("question at picture %u of %u\n",question_figure,figure_count);
   assert(figure_count>=question_figure+3*(BB_SLOT_LAST+1));   /* a picture per copied file after the answer */
   char copy[512];paths(copy,SAVES,id,".sav");
   assert(safe_verify(copy,bytes,sizeof(bytes)) && safe_verify(SAVES "/Legacy.sav",bytes,sizeof(bytes)));
   return;
  }
  /* question-close: Close at the third picture after the answer: the launch stops there and the originals stay; the
   * answer was kept (the claims are written before the plan), so the next launch finishes without asking again */
  close_after_question=3;
  assert(!progress_launch(0,id) && choices_seen==1 && figure_count==question_figure+3);
  assert(safe_verify(SAVES "/Legacy.sav",bytes,sizeof(bytes)) && safe_verify(battery,bytes,sizeof(bytes)));
  gba_saveid_close();
  close_after_question=0;
  assert(progress_launch(0,id) && choices_seen==1 && gba_legacy_complete(id));
  char copy[512];paths(copy,SAVES,id,".sav");
  assert(safe_verify(copy,bytes,sizeof(bytes)) && safe_verify(battery,bytes,sizeof(bytes)));
  return;
 }
 if (!strcmp(arg,"warm")) {
  /* A cartridge known from its hint: no card at all when nothing is copied (as before the figure covered the
   * steps); a copy of old saves shows it, and the figure still climbs to its only 100%. */
  setup();fixture(NULL,true);
  char id[GBA_ID_LEN];
  for (unsigned launch_number=0;launch_number<2;launch_number++) {
   forward_progress=true;figure_count=0;
   gba_launch_progress_begin(record_figure);gba_launch_progress_quiet();
   gba_save_scan_begin();
   assert(gba_saveid_open("Legacy.gba",id));
   gba_save_scan_end();gba_launch_progress_end();forward_progress=false;
   for (unsigned i=1;i<figure_count;i++) assert(figures[i]>=figures[i-1]);
   if (!launch_number) assert(figure_count>3*(BB_SLOT_LAST+1) && figures[0]>=GBA_STEP_PLAN &&
                              figures[figure_count-1]==GBA_STEP_DONE);
   else assert(!figure_count);
   gba_saveid_close();
  }
  fixture(id,true);
  return;
 }
 if (!strncmp(arg,"warm-",5)) {
  /* A warm launch (a known cartridge: no card) of a game imported before, where something changed in 0.9.4's
   * family, so a question comes with nothing drawn before it. HOME > Close inside it stops the launch: the core does
   * not start and nothing is written after the answer. versions: a file of the family was deleted; choose: a new
   * family shared with another cartridge appeared; battery: a folder cannot be read. */
  setup();fixture(NULL,false);
  char id[GBA_ID_LEN];
  listed_launches=true;
  assert(launch("Legacy.gba",id) && gba_legacy_complete(id));
  gba_saveid_close();
  if (!strcmp(arg,"warm-versions")) assert(!remove(SAVES "/Legacy.rtc"));
  else if (!strcmp(arg,"warm-choose")) {
   char full[GBA_ID_LEN],battery[512];
   gba_saveid_header(cart.header,cart.crc,full);
   paths(battery,SAVES,full,".sav");file(battery,bytes,sizeof(bytes));
   peers=10;
  } else {assert(!strcmp(arg,"warm-battery"));directory_fault=STATES;iteration_fault=true;}
  card_files=0;card_walk(BASE,"");qsort(card,card_files,sizeof(card[0]),card_order);
  static char before[64][600];unsigned files=card_files;memcpy(before,card,sizeof(before));
  questions_end_listing=close_in_question=true;forward_progress=true;figure_count=0;
  gba_launch_progress_begin(record_figure);gba_launch_progress_quiet();
  gba_save_scan_begin();
  bool ok=gba_saveid_open("Legacy.gba",id);
  gba_save_scan_end();gba_launch_progress_end();forward_progress=false;close_figure=0;
  directory_fault=NULL;
  assert(!ok && version_questions+choices_seen+battery_questions==1);
  card_files=0;card_walk(BASE,"");qsort(card,card_files,sizeof(card[0]),card_order);
  assert(card_files==files);   /* nothing written after the Close */
  for (unsigned i=0;i<files;i++) assert(!strcmp(card[i],before[i]));
  return;
 }
 if (!strcmp(arg,"versions-close")) {
  /* 0.9.4 wrote its save again after the import: the launch asks which progress to keep. HOME > Close inside that
   * question (-1) must not start the game: the next picture answers that the app is closing. */
  static const char changed[]="progress made in 0.9.4 after the import";
  setup();fixture(NULL,false);
  char id[GBA_ID_LEN];
  listed_launches=true;
  assert(launch("Legacy.gba",id) && gba_legacy_complete(id));
  gba_saveid_close();
  file(SAVES "/Legacy.sav",changed,sizeof(changed));
  questions_end_listing=close_in_question=true;
  assert(!progress_launch(0,id) && version_questions==1);
  gba_saveid_close();
  close_in_question=false;version_choice=0;
  assert(progress_launch(0,id) && version_questions==2);
  assert(safe_verify(SAVES "/Legacy.sav",changed,sizeof(changed)));
  return;
 }
 setup();fixture(NULL,true);
 for (unsigned i=0;i<138;i++) {
  char other[512];snprintf(other,sizeof(other),SAVES "/Other %03u.sav",i);file(other,bytes,sizeof(bytes));
 }
 char id[GBA_ID_LEN];
 if (!*arg) {
  assert(progress_launch(0,id) && gba_legacy_complete(id));
  printf("%u\n",figure_count-check_figures);   /* bookkeeping pictures: the close loop's count */
  fprintf(stderr,"progress:");for (unsigned i=0;i<figure_count;i++) fprintf(stderr," %u",figures[i]/10);fprintf(stderr,"\n");
  fixture(id,true);
  return;
 }
 /* Close at the n-th bookkeeping picture: the launch stops there, the originals stay, and the next launch finishes
  * the import with every file in place (its figure again ends at its only 100%). */
 unsigned n=(unsigned)strtoul(arg,NULL,10);
 assert(n && !progress_launch(n,id) && figure_count==check_figures+n && !choices_seen);
 assert(safe_verify(SAVES "/Legacy.sav",bytes,sizeof(bytes)));
 gba_saveid_close();
 assert(progress_launch(0,id) && gba_legacy_complete(id) && !choices_seen && !battery_questions);
 fixture(id,true);
}

int main(int argc,char **argv)
{
 assert(argc==2);
 setvbuf(stdout,NULL,_IOLBF,0);
 cart.digest[0]=0x45;
 memcpy(cart.header+0xac,"TEST",4);
 memcpy(old_state.head.magic,"BBGBAST1",8);
 old_state.head.version=1;old_state.head.bytes=sizeof(old_state.payload);
 old_state.head.content_bytes=cart.size;
 old_state.head.identity=crc32(0,cart.header,sizeof(cart.header));
 old_state.payload[3]=17;old_state.head.crc=crc32(0,old_state.payload,sizeof(old_state.payload));
 if (!strcmp(argv[1],"downgrade")) downgrade();
 else if (!strcmp(argv[1],"first-downgrade")) first_downgrade();
 else if (!strcmp(argv[1],"incomplete")) incomplete();
 else if (!strcmp(argv[1],"interrupted")) interrupted();
 else if (!strcmp(argv[1],"launch-directory-cache")) {
  setup();
  fixture(NULL,true);
  gba_save_scan_begin();
  assert(gba_save_scan_absent(SAVES "/unused.sav"));
  assert(!gba_save_scan_absent(SAVES "/Legacy.sav"));
  char id[GBA_ID_LEN],target[512];
  assert(gba_saveid_open("Legacy.gba",id));
  paths(target,STATES,id,".state10");
  assert(!gba_save_scan_absent(target));
  paths(target,SAVES,id,".sav");
  assert(safe_verify(target,bytes,sizeof(bytes)) && !gba_save_scan_absent(target));
  assert(gba_save_scan_absent(SAVES "/unrelated.sav"));
  assert(battery_scans==1);
  assert(gba_save_scan_absent(STATES "/New.state10"));
  file(STATES "/New.state10.tmp",&old_state,offsetof(state,digest));
  gba_save_scan_changed(STATES "/New.state10.tmp");
  assert(!gba_save_scan_absent(STATES "/New.state10"));
  gba_save_scan_end();
  assert(!gba_save_scan_absent(SAVES "/unrelated.sav"));
 } else if (!strcmp(argv[1],"directories")) {
  setup(); fixture(NULL,false);
  char id[GBA_ID_LEN];
  directory_fault=STATES;
  assert(gba_saveid_open("Legacy.gba",id));
  assert(battery_questions==1 && !choices_seen && !gba_legacy_complete(id));
  iteration_fault=true;
  assert(gba_saveid_open("Legacy.gba",id));
  assert(battery_questions==2 && !choices_seen && !gba_legacy_complete(id));
  directory_fault=SAVES;
  assert(gba_saveid_open("Legacy.gba",id));
  assert(battery_questions==3 && !choices_seen);
  directory_fault=NULL;
  assert(gba_saveid_open("Legacy.gba",id));
  fixture(id,false);
 } else if (!strcmp(argv[1],"damaged")) {
  setup(); fixture(NULL,true);
  file(SAVES "/Legacy.id",bytes,sizeof(bytes));
  char id[GBA_ID_LEN];
  assert(gba_saveid_open("Legacy.gba",id) && choices_seen==1);
  assert(safe_verify(SAVES "/Legacy.id",bytes,sizeof(bytes)));
  fixture(id,true);
 } else if (!strcmp(argv[1],"combined")) {
  setup();
  fixture(NULL,false);
  char old[GBA_ID_LEN],source[512],target[512],id[GBA_ID_LEN];
  gba_saveid_header(cart.header,cart.sample,old);memcpy(old,"gbs",3);
  paths(source,STATES,old,".state10.tmp");
  file(source,&old_state,offsetof(state,digest));
  uint32_t hash=2166136261u;
  for(const char *c="Legacy.gba";*c;c++)hash=(hash^(unsigned char)*c)*16777619u;
  snprintf(source,sizeof(source),CONFIG "/gba-%08x.ini",hash);
  static const char settings[]="smoothing=1\n";
  file(source,settings,sizeof(settings));
  assert(gba_saveid_open("Legacy.gba",id) && !choices_seen);
  fixture(id,false);
  paths(target,CONFIG,id,".ini");assert(safe_verify(target,settings,sizeof(settings)));
  paths(target,STATES,id,".state10.tmp");
  state upgraded=old_state;upgraded.head.version=2;memcpy(upgraded.digest,cart.digest,sizeof(upgraded.digest));
  assert(safe_verify(target,&upgraded,sizeof(upgraded)));
 } else if (!strcmp(argv[1],"records")) {
  /* SD full or a write error on the claim or the import plan, both written
   * before any copy: ask before starting without the save, keep the originals. */
  const char *records[]={".legacy-claim",".import-plan"};
  const int errors[]={ENOSPC,EIO};
  setup(); fixture(NULL,false);
  char id[GBA_ID_LEN];
  for (unsigned r=0;r<2;r++) for (unsigned e=0;e<2;e++) {
   unsigned before=battery_questions;
   write_fault=records[r];write_errno=errors[e];
   assert(gba_saveid_open("Legacy.gba",id));
   write_fault=NULL;write_errno=EIO;
   assert(battery_questions==before+1 && !choices_seen && !gba_legacy_complete(id));
   assert(safe_verify(SAVES "/Legacy.sav",bytes,sizeof(bytes)));
   gba_saveid_close();
  }
  assert(gba_saveid_open("Legacy.gba",id) && battery_questions==4);
  fixture(id,false);
 } else if (!strcmp(argv[1],"continue-copy")) {
  /* SD full while copying the Continue point (not the battery): ask, keep the original. */
  setup(); fixture(NULL,true);
  char id[GBA_ID_LEN];
  write_fault=".state10";
  assert(gba_saveid_open("Legacy.gba",id));
  write_fault=NULL;
  assert(battery_questions==1 && !choices_seen && !gba_legacy_complete(id));
  gba_saveid_close();
  assert(gba_saveid_open("Legacy.gba",id) && battery_questions==1 && gba_legacy_complete(id));
  fixture(id,true);
 } else if (!strcmp(argv[1],"later-family")) {
  /* The save was adopted; then a 0.9.4 full-CRC family appears (a downgrade wrote it).
   * A folder that cannot be read or a claim that cannot be written asks first. */
  setup(); fixture(NULL,false);
  char id[GBA_ID_LEN],full[GBA_ID_LEN],battery[512];
  assert(gba_saveid_open("Legacy.gba",id) && gba_legacy_complete(id) && !battery_questions);
  gba_saveid_close();
  gba_saveid_header(cart.header,cart.crc,full);
  paths(battery,SAVES,full,".sav");file(battery,bytes,sizeof(bytes));
  directory_fault=STATES;
  assert(gba_saveid_open("Legacy.gba",id) && battery_questions==1);
  directory_fault=NULL;
  gba_saveid_close();
  write_fault=".legacy-claim";write_errno=ENOSPC;
  assert(gba_saveid_open("Legacy.gba",id) && battery_questions==2);
  write_fault=NULL;write_errno=EIO;
  gba_saveid_close();
  assert(safe_verify(battery,bytes,sizeof(bytes)));
 } else if (!strcmp(argv[1],"battery-copy")) {
  /* SD full while copying the battery: ask before starting without it. */
  setup(); fixture(NULL,false);
  char id[GBA_ID_LEN];
  write_fault=".sav";
  assert(gba_saveid_open("Legacy.gba",id));
  write_fault=NULL;
  assert(battery_questions==1 && !choices_seen && !gba_legacy_complete(id));
  assert(safe_verify(SAVES "/Legacy.sav",bytes,sizeof(bytes)));
  gba_saveid_close();
  assert(gba_saveid_open("Legacy.gba",id) && battery_questions==1);
  fixture(id,false);
 } else if (!strcmp(argv[1],"peers")) {
  /* Ten same-code cartridges: eight read in full under the loading card,
   * the two left unread keep their claim, so the player is asked. */
  setup(); fixture(NULL,false);
  char id[GBA_ID_LEN],full[GBA_ID_LEN],battery[512];
  gba_saveid_header(cart.header,cart.crc,full);   /* 0.9.4's full-CRC family: any same-code cartridge may own it */
  paths(battery,SAVES,full,".sav");file(battery,bytes,sizeof(bytes));
  peers=10;unrelated_peers=200;
  assert(gba_saveid_open("Legacy.gba",id));
  assert(peer_reads==8 && progress_total==10 && progress_done==10 && progress_calls>=10);
  assert(!unrelated_headers);
  assert(choices_seen>=1);
 } else if (!strcmp(argv[1],"peer-launches")) {
  /* Start empty with 20 same-code cartridges in the library: each launch reads
   * the next 8 in full; once all are known, an unchanged library is not
   * checked again; a changed cartridge brings one cheap re-check of the set. */
  setup(); fixture(NULL,false);
  char id[GBA_ID_LEN],full[GBA_ID_LEN],battery[512],rom[32];
  gba_saveid_header(cart.header,cart.crc,full);
  paths(battery,SAVES,full,".sav");file(battery,bytes,sizeof(bytes));
  peers=20;choose_answer=0;
  for (unsigned i=0;i<peers;i++){snprintf(rom,sizeof(rom),"peer%u.gba",i);file(rom,bytes,sizeof(bytes));}
  const unsigned reads[]={8,16,20,20,20,20};
  for (unsigned launch=0;launch<6;launch++) {
   unsigned asked=choices_seen,checks=peer_checks;
   progress_done=0;
   if (launch==4) {   /* one cartridge changed on the card */
    struct timespec t[2]={{.tv_nsec=UTIME_OMIT},{.tv_sec=1234567}};
    assert(!utimensat(AT_FDCWD,"peer7.gba",t,0));
   }
   if (launch==5) {   /* 0.9.4 wrote its old save again (a downgrade, then this version) */
    struct timespec t[2]={{.tv_nsec=UTIME_OMIT},{.tv_sec=2345678}};
    assert(!utimensat(AT_FDCWD,battery,t,0));
   }
   assert(gba_saveid_open("Legacy.gba",id));
   gba_saveid_close();
   assert(peer_reads==reads[launch]);
   assert(choices_seen==asked+1);   /* peer0 really shares it: asked each launch */
   if (launch==3) assert(peer_checks==checks);          /* unchanged set: nothing re-checked */
   if (launch>=4) assert(peer_checks==checks+peers);    /* changed set or old save: cheap re-check, no full read */
  }
  assert(safe_verify(battery,bytes,sizeof(bytes)));
 } else if (!strcmp(argv[1],"peers-close")) {
  /* Close (or a power-off from HOME) while checking: stop between cartridges. */
  setup(); fixture(NULL,false);
  char id[GBA_ID_LEN],full[GBA_ID_LEN],battery[512];
  gba_saveid_header(cart.header,cart.crc,full);   /* 0.9.4's full-CRC family: any same-code cartridge may own it */
  paths(battery,SAVES,full,".sav");file(battery,bytes,sizeof(bytes));
  peers=10;close_at=3;
  assert(!gba_saveid_open("Legacy.gba",id));
  assert(peer_reads==3 && !choices_seen && !gba_legacy_complete(id));
  assert(safe_verify(SAVES "/Legacy.sav",bytes,sizeof(bytes)));
 } else if (!strcmp(argv[1],"copy-progress")) {
  /* A whole old family: one loading-card frame per copied file; a close after the third file stops the copy and
   * leaves the game unopened, and the next launch finishes it with every file in place. */
  setup(); fixture(NULL,true);
  char id[GBA_ID_LEN];
  copy_calls=0;copy_close_at=3;
  assert(!gba_saveid_open("Legacy.gba",id) && copy_calls==3);
  copy_close_at=0;copy_calls=0;
  assert(gba_saveid_open("Legacy.gba",id) && copy_calls>3*(BB_SLOT_LAST+1));
  assert(!choices_seen);
  fixture(id,true);
 } else if (!strcmp(argv[1],"single-read")) {
  /* A whole old family: each original is read once, in full (it was read twice, the first time with no frame drawn). */
  setup(); fixture(NULL,true);
  char id[GBA_ID_LEN];
  count_reads=true;
  assert(gba_saveid_open("Legacy.gba",id) && gba_legacy_complete(id) && !choices_seen && !battery_questions);
  count_reads=false;
  unsigned sources=0;
  const char *const dirs[]={SAVES,STATES,CONFIG};
  for (unsigned d=0;d<3;d++) {
   DIR *dir=__real_opendir(dirs[d]);assert(dir);
   for (struct dirent *e;(e=__real_readdir(dir));) {
    if (strncmp(e->d_name,"Legacy.",7)) continue;
    char path[512];struct stat st;
    assert(snprintf(path,sizeof(path),"%s/%s",dirs[d],e->d_name)<512 && !stat(path,&st));
    unsigned at=0;
    while (at<original_count && strcmp(originals[at].path,path)) at++;
    if (at==original_count) {fprintf(stderr,"%s never read\n",path);assert(0);}
    if (originals[at].opens!=1 || originals[at].bytes!=(size_t)st.st_size)
     fprintf(stderr,"%s: %u opens, %zu of %lld bytes\n",path,originals[at].opens,originals[at].bytes,(long long)st.st_size);
    assert(originals[at].opens==1 && originals[at].bytes==(size_t)st.st_size);
    sources++;
   }
   closedir(dir);
  }
  assert(sources==original_count && sources>3*(BB_SLOT_LAST+1));
  fixture(id,true);
 } else if (!strcmp(argv[1],"list-close")) {
  /* Close while the old family is listed (before any copy or plan): the card is up and the close stops the launch;
   * nothing is copied and the next launch does the whole import. */
  setup(); fixture(NULL,true);
  char id[GBA_ID_LEN];
  list_close_at=2;
  assert(!gba_saveid_open("Legacy.gba",id) && list_calls==2 && !copy_calls && !plan_written());
  DIR *dir=__real_opendir(STATES);assert(dir);
  for (struct dirent *e;(e=__real_readdir(dir));) assert(e->d_name[0]=='.' || !strncmp(e->d_name,"Legacy.",7));
  closedir(dir);
  list_close_at=0;
  assert(gba_saveid_open("Legacy.gba",id) && gba_legacy_complete(id) && !choices_seen && !battery_questions);
  fixture(id,true);
 } else if (!strcmp(argv[1],"launch-card") || !strcmp(argv[1],"launch-card-none")) {
  /* The loading card a launch draws while it lists and copies 0.9.4's saves comes after the menu was released for the
   * game: nothing of the menu may be made again then. 129630ef5 drew it from the listing's first file: the shelf
   * was rebuilt behind the card and its spine atlases stayed held through the whole game (Old: 373 KB less heap). */
  setup();
  const bool family=!strcmp(argv[1],"launch-card");
  if (family) fixture(NULL,true);
  char id[GBA_ID_LEN];
  draw_cards=true;
  for (unsigned launch=0;launch<2;launch++) {
   launch_menu_open();launch_menu_reset_counts();launch_menu_release();
   assert(gba_saveid_open("Legacy.gba",id));
   /* core init: what the menu still holds now stays held until the game ends */
   printf("launch card, %s, launch %u: %u card frames, shelf made %u times, held at core init %u\n",
    family?"old saves":"no old saves",launch+1,launch_card_frames(),launch_menu_shelf_builds(),launch_menu_shelf_alive());
   assert(!launch_menu_shelf_alive() && !launch_menu_shelf_builds());
   if (family && !launch) assert(launch_card_frames()>0);
   if (!family) assert(!launch_card_frames());
   assert(scene_menu_may_build && !scene_menu_may_build("shelf") && scene_menu_refusals()>0);
   gba_saveid_close();launch_menu_end();
   assert(scene_menu_may_build("shelf"));
  }
  if (family) assert(gba_legacy_complete(id));
 } else if (!strncmp(argv[1],"first-launch",12)) {
  if (!strncmp(argv[1]+12,"-progress",9)) first_launch_progress(argv[1]+21+(argv[1][21]=='-'));
  else first_launch(argv[1]+12);
 } else if (!strcmp(argv[1],"count") || !strcmp(argv[1],"listed-count")) {
  listed_launches=argv[1][0]=='l';
  setup();fixture(NULL,false);
  char id[GBA_ID_LEN];operation=0;
  assert(launch("Legacy.gba",id));
  printf("%u\n",operation);
 } else if (!strcmp(argv[1],"listed-twice")) {
  /* Older flat saves launched twice with the listing on: the second launch writes its records again over the first
   * ones (their .tmp stages are names the listing never saw: the card must answer for them). */
  listed_launches=true;setup();fixture(NULL,false);
  char id[GBA_ID_LEN];
  for (unsigned i=0;i<2;i++) {assert(launch("Legacy.gba",id) && gba_legacy_complete(id));gba_saveid_close();}
 } else if (!strncmp(argv[1],"listed-",7)) {
  listed_launches=true;
  test((unsigned)strtoul(argv[1]+7,NULL,10),false);
 } else test((unsigned)strtoul(argv[1],NULL,10),!strcmp(argv[1],"whole"));
}
