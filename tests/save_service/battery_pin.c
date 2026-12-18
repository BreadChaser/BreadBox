/* A state puts an older game over a save that may have moved on. The game's next save would write its older view over
 * the newer one, and the Backups ring (ten entries shared with postcards) would forget the newer one. The save on the
 * card is pinned in Backups in front of the first write that changes it after such a state was loaded (battery_pin.c; two counters, so coalesced snapshots and clock-write failures cannot lose it; a state captured while the pin is armed carries the fact in its comparison image into the next session);
 * without the pin there is no write. Cases: (a) a postcard older than the save, a restart in between; (b) a postcard from
 * another save slot is refused; (c) rewind sessions; (d) an older Continue over a newer save; sessions in a row; a pin that
 * cannot be written. GPL-2.0-or-later. */
#include "bb_save.h"
#include "bb_state_disk.h"
#include "history.h"
#include "safefile.h"
#include "bb_save_pin.h"
void *battery_pin_rewind_copy(void *dst, const void *src, size_t n);
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <zlib.h>

#ifdef WRAP_SAFE_WRITE
bool __real_safe_write(const char *path,const safe_format_t *fmt,const void *data,bool keep_backup);
bool fail_battery;
bool __wrap_safe_write(const char *path,const safe_format_t *fmt,const void *data,bool keep_backup)
{size_t n=strlen(path);if(fail_battery && n>=4 && !strcmp(path+n-4,".sav"))return false;return __real_safe_write(path,fmt,data,keep_backup);}
#endif
enum { SAVE = 128 };
static unsigned char ram[SAVE], position, owner_digest[BB_STATE_OWNER_BYTES];
static uint32_t generation;
bool breadbox_import_busy(void){return false;}
void log_printf(const char *text, ...) {(void)text;}
static size_t size(void){return 16;}
static bool encode(void *p, size_t n, size_t *len){assert(n==16);memset(p,position,n);*len=n;return true;}
static bb_state_result decode_result=BB_STATE_OK;
static bb_state_result decode(const void *p, size_t n, bool keep){assert(n==16 && !keep);if(decode_result==BB_STATE_OK)position=*(const unsigned char *)p;return decode_result;}
static bool battery(void **p, size_t *n){*p=ram;*n=SAVE;return true;}
static uint32_t gen(void){return generation;}
static bool owner(const char *key, unsigned char *out){(void)key;memcpy(out,owner_digest,sizeof(owner_digest));return true;}
static unsigned rtc_now[3]={1,2,3};
static size_t rtc_size(void){return sizeof(rtc_now);}
static bool rtc_get(void *p,size_t n){assert(n==sizeof(rtc_now));memcpy(p,rtc_now,n);return true;}
static bool rtc_set(const void *p,size_t n){assert(n==sizeof(rtc_now));memcpy(rtc_now,p,n);return true;}
static bool rtc_ok(const void *p,size_t n){(void)p;(void)n;return true;}
static const bb_save_ops ops={.state_size=size,.state_save=encode,.state_load=decode,.battery=battery,.battery_generation=gen,
 .state_owner=owner,.state_magic="BBPINST1",.rtc_magic="BBPINRT1",.rtc_size=rtc_size,.rtc_get=rtc_get,.rtc_set=rtc_set,.rtc_valid=rtc_ok};
static const bb_system_t system_ops={.id="test",.save=&ops};
static bb_save_config config;
static void begin(const char *base, const char *group)
{
 config=(bb_save_config){.system=&system_ops,.key=group,.history_key=group,.battery_path="battery.sav",.state_base=base,
  .identity=7,.content_bytes=512,.verified_owner=owner_digest};
 char error[128];memset(ram,0,sizeof(ram));assert(bb_save_begin(&config,error,sizeof(error)));
}
/* the game saves: its view of the world goes into the battery, as a game does */
static void game_saves(void){memset(ram,position,SAVE);generation++;assert(bb_save_flush());}
static void expect_ram_at(unsigned char v,int line){for(unsigned i=0;i<SAVE;i++)if(ram[i]!=v){fprintf(stderr,"line %d: save holds %u, wanted %u\n",line,ram[i],v);assert(!"save");}}
#define expect_ram(v) expect_ram_at(v,__LINE__)
static unsigned pins(const char *group, unsigned char want)   /* pins in Backups: all, or those holding 'want' x128 (want 0: all) */
{
 hist_entry_t list[32];int n=history_list(group,true,list,32);assert(n>=0);unsigned c=0;
 for(int i=0;i<n;i++){
  if(list[i].kind!=HIST_CARD_PIN || strcmp(list[i].ext,".sav") || list[i].size!=SAVE)continue;
  unsigned char b[SAVE];FILE *f=fopen(list[i].path,"rb");assert(f && fread(b,1,SAVE,f)==SAVE);fclose(f);
  bool same=true;for(unsigned k=0;k<SAVE;k++)same&=b[k]==want;
  c+=!want || same;
 }
 return c;
}
static bool in_ring(const char *group, unsigned char want)
{
 hist_entry_t list[32];int n=history_list(group,false,list,32);assert(n>=0);
 for(int i=0;i<n;i++){
  if(strcmp(list[i].ext,".sav") || list[i].size!=SAVE)continue;
  unsigned char b[SAVE];FILE *f=fopen(list[i].path,"rb");assert(f && fread(b,1,SAVE,f)==SAVE);fclose(f);
  bool same=true;for(unsigned k=0;k<SAVE;k++)same&=b[k]==want;
  if(same)return true;
 }
 return false;
}
/* the rewind engine captured a step: play went on, the next rewind is a new session */
static void play_on(void){char a=0,b=0;battery_pin_rewind_copy(&a,&b,1);}
/* the comparison image of a state file: its last SAVE bytes before the owner trailer (header 28 B, core 16 B, image, trailer) */
static bool state_image(const char *path,unsigned char *out)
{
 FILE *f=fopen(path,"rb");if(!f)return false;
 bool ok=!fseek(f,(long)(sizeof(bb_state_header)+16),SEEK_SET) && fread(out,1,SAVE,f)==SAVE;
 fclose(f);return ok;
}
static void copy(const char *from, const char *to)
{
 FILE *a=fopen(from,"rb"),*b=fopen(to,"wb");assert(a && b);int c;while((c=fgetc(a))!=EOF)fputc(c,b);fclose(a);fclose(b);
}

int main(int argc,char **argv)
{
 assert(argc==2 && !chdir(argv[1]));history_set_root("history");owner_digest[0]=1;
 /* (a) a postcard made before the save moved on, loaded after a restart */
 begin("game","pin-a");position=1;game_saves();assert(bb_save_state(3,true));
 position=5;game_saves();assert(bb_save_end(false));
 begin("game","pin-a");expect_ram(5);
 assert(pins("pin-a",0)==0);
 assert(bb_save_state(3,false) && position==1);
 expect_ram(5);assert(pins("pin-a",0)==0);                 /* the load touches neither the save nor Backups */
 assert(bb_save_state(3,false));                             /* loaded twice: still one pin below */
 game_saves();                                               /* the stale view is written back: 1s over 5s */
 assert(pins("pin-a",0)==1 && pins("pin-a",5)==1);          /* the newer save was pinned in front of it */
 assert(in_ring("pin-a",5));                                 /* the ring keeps it for now ... */
 for(unsigned char v=20;v<40;v++){position=v;game_saves();}  /* ... until later saves push it out */
 assert(!in_ring("pin-a",5) && pins("pin-a",5)==1 && pins("pin-a",0)==1);   /* the pin stays, and later saves pin nothing */
 {hist_entry_t e[4];int n=history_list("pin-a",true,e,4);assert(n==3 && e[0].kind==HIST_CARD_PIN);   /* and comes back through Backups */
  assert(history_take(&e[0],"restored.sav"));FILE *f=fopen("restored.sav","rb");assert(f);unsigned char b[SAVE];
  assert(fread(b,1,SAVE,f)==SAVE && b[0]==5 && b[SAVE-1]==5);fclose(f);}
 assert(bb_save_end(false));
 /* a postcard that holds the live save arms nothing */
 begin("game","pin-a2");position=2;game_saves();assert(bb_save_state(4,true));position=9;
 assert(bb_save_state(4,false) && position==2);position=3;game_saves();assert(pins("pin-a2",0)==0);
 assert(bb_save_end(false));
 /* sessions in a row: a load in one game arms nothing in the next, nor in the same game started again */
 begin("game","pin-a");expect_ram(3);assert(bb_save_state(3,false));assert(bb_save_end(false));   /* armed, but no save in this session */
 begin("game","pin-a");position=60;game_saves();assert(pins("pin-a",0)==0);assert(bb_save_end(false));   /* same game again */
 begin("game","pin-a3");position=61;game_saves();position=62;game_saves();assert(pins("pin-a3",0)==0);assert(bb_save_end(false));   /* another game */
 /* snapshots that coalesce: the game's exit queues the save three times in a row (gba.c) with the writer not yet awake */
 begin("game","pin-q");position=1;game_saves();assert(bb_save_state(6,true));position=4;game_saves();
 assert(bb_save_state(6,false) && position==1);
 memset(ram,2,SAVE);generation++;assert(bb_save_queue() && bb_save_queue() && bb_save_queue() && bb_save_flush());
 assert(pins("pin-q",4)==1);
 assert(bb_save_end(false));
 /* a failing clock write in front of the battery write must not lose the pin either */
 begin("game","pin-r");position=1;game_saves();assert(bb_save_state(7,true));position=4;game_saves();
 assert(bb_save_state(7,false));
 assert(!mkdir("battery.rtc.tmp",0700));{FILE *f=fopen("battery.rtc.tmp/x","w");assert(f);fclose(f);}
 memset(ram,2,SAVE);generation++;rtc_now[0]++;assert(!bb_save_flush());
 assert(!unlink("battery.rtc.tmp/x") && !rmdir("battery.rtc.tmp"));
 assert(bb_save_flush() && pins("pin-r",4)==1);
 assert(bb_save_end(false));
 /* (b) a postcard of another save slot: owner differs, nothing loads, nothing is pinned or touched there */
 begin("slotA","pin-sa");position=3;game_saves();assert(bb_save_state(1,true));assert(bb_save_end(false));
 owner_digest[0]=2;
 begin("slotB","pin-sb");position=8;game_saves();
 copy("slotA.state1","slotB.state1");
 assert(!bb_save_state(1,false) && position==8);expect_ram(8);position=9;game_saves();assert(pins("pin-sb",0)==0);
 assert(bb_save_end(false));owner_digest[0]=1;
 /* (c) rewind sessions: a session before any save of the game pins nothing; after one, the first write pins */
 begin("game","pin-c0");bb_save_rewinding();position=44;game_saves();assert(pins("pin-c0",0)==0);assert(bb_save_end(false));
 begin("game","pin-c");position=1;game_saves();
 bb_save_rewinding();assert(pins("pin-c",0)==0);bb_save_rewinding();   /* one session, two steps: one pin */
 position=6;game_saves();assert(pins("pin-c",0)==1 && pins("pin-c",1)==1);
 position=7;game_saves();assert(pins("pin-c",0)==1);               /* later saves: nothing */
 play_on();bb_save_rewinding();position=8;game_saves();assert(pins("pin-c",0)==2 && pins("pin-c",7)==1);   /* a new session: a new pin */
 assert(bb_save_end(false));
 /* a save the game made a moment ago, not yet written, reaches the card when the rewind starts */
 begin("game","pin-c2");position=1;game_saves();
 memset(ram,7,SAVE);generation++;
 bb_save_rewinding();position=1;game_saves();assert(pins("pin-c2",7)==1);
 assert(bb_save_end(false));
 /* (d) an older Continue over a newer save: a cut between the save and the Continue */
 begin("game","pin-d");position=1;game_saves();assert(bb_save_state(BB_SLOT_CONTINUE,true));assert(bb_save_end(false));
 copy("game.state10","old.state10");
 begin("game","pin-d");position=7;game_saves();assert(bb_save_end(false));   /* the new save and a new Continue ... */
 copy("old.state10","game.state10");                                           /* ... of which only the old one survived the cut */
 begin("game","pin-d");expect_ram(7);
 assert(bb_save_state(BB_SLOT_CONTINUE,false) && position==1);
 expect_ram(7);position=1;game_saves();assert(pins("pin-d",7)==1);
 assert(bb_save_end(false));
 /* a core that refuses the state before it changes anything (BB_STATE_OTHER): the newer game still runs, nothing is armed */
 begin("game","pin-o");position=1;game_saves();assert(bb_save_state(12,true));position=4;game_saves();
 decode_result=BB_STATE_OTHER;assert(!bb_save_state(12,false) && position==4);decode_result=BB_STATE_OK;
 expect_ram(4);position=9;game_saves();assert(pins("pin-o",0)==0);
 assert(bb_save_end(false));
 /* across sessions: a Continue loaded over a newer save, the player quits before the game saves; the Continue point made
  * at the quit holds the older view and the newer save. The next session's Continue must still arm the pin. */
 begin("game","pin-x");position=1;game_saves();assert(bb_save_state(8,true));position=5;game_saves();assert(bb_save_end(false));
 begin("game","pin-x");assert(bb_save_state(8,false) && position==1);        /* older view over the newer save: armed */
 assert(bb_save_state(9,true));                                              /* a postcard made now (as a quit's Continue would be) */
 {unsigned char img[SAVE];assert(state_image("game.state9",img) && img[0]==(unsigned char)(5^0xff) && !memcmp(img+1,ram+1,SAVE-1));}   /* marked: first byte flipped, the rest the battery's */
 assert(bb_save_end(false));
 begin("game","pin-x");expect_ram(5);assert(bb_save_state(9,false) && position==1);   /* the card holds the 5; the image is marked: armed */
 position=1;game_saves();assert(pins("pin-x",5)==1);                          /* guarded */
 assert(bb_save_end(false));
 /* an unarmed capture's image is the battery byte for byte */
 begin("game","pin-u");position=1;game_saves();assert(bb_save_state(10,true));
 {unsigned char img[SAVE];assert(state_image("game.state10",img) && !memcmp(img,ram,SAVE));}
 assert(bb_save_end(false));
 /* after the pin the next capture is unmarked again (the older game's write pinned the 5) */
 begin("game","pin-p");position=1;game_saves();assert(bb_save_state(11,true));position=5;game_saves();assert(bb_save_state(11,false));
 position=1;game_saves();assert(pins("pin-p",5)==1);assert(bb_save_state(12,true));
 {unsigned char img[SAVE];assert(state_image("game.state12",img) && !memcmp(img,ram,SAVE));}
 assert(bb_save_end(false));
 /* a cut in the state's write leaves the old state or the new one, each with its own arming (no second file): the new
  * state's complete .tmp (cut before the rename) is read in place of the old one and arms; the old one arms by its image */
 begin("game","pin-k");position=1;game_saves();assert(bb_save_state(6,true));position=5;game_saves();assert(bb_save_end(false));
 begin("game","pin-k");assert(bb_save_state(6,false) && position==1);        /* armed */
 assert(bb_save_state(7,true));copy("game.state7","new.state7");assert(bb_save_end(false));
 assert(!rename("new.state7","game.state7.tmp") && !unlink("game.state7"));   /* the cut: only the finished .tmp is left */
 begin("game","pin-k");expect_ram(5);assert(bb_save_state(7,false) && position==1);position=1;game_saves();assert(pins("pin-k",5)==1);
 assert(bb_save_end(false));
 /* a state is never refused for guard reasons, whatever stands where the old marker file used to be, and a leftover
  * marker from an earlier build is neither read nor deleted */
 {FILE *f=fopen("battery.sav.older","wb");assert(f && fputc(1,f)==1 && !fclose(f));}
 assert(!mkdir("battery.sav.older.tmp",0700));
 begin("game","pin-r2");position=1;game_saves();assert(bb_save_state(13,true));position=5;game_saves();
 assert(bb_save_state(13,false) && position==1);assert(bb_save_state(14,true) && bb_save_state(BB_SLOT_CONTINUE,true));
 assert(bb_save_end(false));
 assert(!access("battery.sav.older",F_OK) && !rmdir("battery.sav.older.tmp") && !unlink("battery.sav.older"));
 begin("game","pin-r3");position=1;game_saves();position=2;game_saves();assert(pins("pin-r3",0)==0);   /* (a leftover marker armed nothing) */
 assert(bb_save_end(false));
 /* a pin that cannot be written: the older game is loaded, its write is not made (the card keeps the newer save) */
 begin("game","pin-e");position=1;game_saves();assert(bb_save_state(5,true));position=4;game_saves();
 assert(bb_save_state(5,false) && position==1);
 history_set_root("blocked");{FILE *f=fopen("blocked","wb");assert(f);fclose(f);}   /* a file where Backups should be */
 memset(ram,position,SAVE);generation++;assert(!bb_save_flush());
 {safe_format_t fmt={.size=SAVE};safe_info_t info;unsigned char *p=safe_load("battery.sav",&fmt,0,&info);assert(p && p[0]==4);free(p);}
 history_set_root("history");
 assert(bb_save_flush() && pins("pin-e",4)==1);                 /* with room again the write is made, after the pin */
 {safe_format_t fmt={.size=SAVE};safe_info_t info;unsigned char *p=safe_load("battery.sav",&fmt,0,&info);assert(p && p[0]==1);free(p);}
 assert(bb_save_end(false));
 puts("An older game over a newer save: the save is pinned in Backups in front of the first write (postcard, Continue, rewind), "
      "also through coalesced snapshots, clock-write failures and a quit before the game saves; no pin no write; nothing armed "
      "across unrelated sessions; another slot's postcard refused; the pin outlives the ring PASS");
 return 0;
}
