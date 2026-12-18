/* A heap too fragmented for one block of a state (Old 3DS during a GBA game: largest free block
 * 543,408 of the 557,116 bytes a Mario Golf state needs) must not refuse a postcard save, a postcard
 * load on a later launch or a Continue load: the main thread's state buffers fall back to linear
 * memory, and every such buffer is given back. On the real save service, final files, safe files
 * and history, under ASan/UBSan. */
#define main legacy_check_main
#include "check.c"
#undef main
#include <errno.h>
#include <pthread.h>
#include "bb_slots.h"
static pthread_t main_thread;
static bool on_main(void){return pthread_equal(pthread_self(),main_thread);}
/* While fragmented, the main thread's heap has no block of a whole state (172 bytes here) or of a
 * battery copy (128 bytes) - the sizes the save service asks for in one piece. */
static bool fragmented,everywhere;
static unsigned refused_blocks;
void *__real_malloc(size_t);
void *__wrap_malloc(size_t n)
{
 if(fragmented && (on_main() || __atomic_load_n(&everywhere,__ATOMIC_ACQUIRE)) && (n==172 || n==128)){
  __atomic_add_fetch(&refused_blocks,1,__ATOMIC_RELAXED);return NULL;}
 return __real_malloc(n);
}
/* The first payload byte (the state's position) of a file; -1 if missing. */
static int file_position(const char *path)
{
 FILE *f=fopen(path,"rb");if(!f)return -1;
 int p=fseek(f,28,SEEK_SET)?-1:fgetc(f);fclose(f);return p;
}
static void corrupt_body(const char *path)   /* header intact, payload no longer matches its CRC */
{
 FILE *f=fopen(path,"r+b");assert(f && !fseek(f,28+5,SEEK_SET));
 int c=fgetc(f);assert(c!=EOF && !fseek(f,28+5,SEEK_SET) && fputc(c^0x5a,f)!=EOF && !fclose(f));
}
/* The SD card fails a rewind (an I/O error that sets no stream error flag). */
static bool rewind_fails;
int __real_fseek(FILE *f,long offset,int whence);
int __wrap_fseek(FILE *f,long offset,int whence)
{
 if(__atomic_load_n(&rewind_fails,__ATOMIC_ACQUIRE) && offset==0 && whence==SEEK_SET){errno=EIO;return -1;}
 return __real_fseek(f,offset,whence);
}
static unsigned linear_live,linear_used,linear_cap=~0u;
void *linearAlloc(size_t bytes)
{
 assert(on_main());
 if(linear_live>=linear_cap)return NULL;
 linear_live++;linear_used++;
 return __real_malloc(bytes);
}
void linearFree(void *data)
{
 assert(on_main() && data && linear_live);
 linear_live--;
 free(data);
}
static char top[512];
int main(int argc,char **argv)
{
 assert(argc==2 && getcwd(top,sizeof(top)) && !chdir(argv[1]));
 main_thread=pthread_self();
 history_set_root("history");
 const unsigned postcard=(unsigned)bb_slot_file(1);
 /* First launch: a postcard saved while the heap is fragmented. */
 begin();position=41;fragmented=true;
 assert(bb_save_state(postcard,true));
 fragmented=false;assert(bb_save_end(false));bb_save_settle();
 assert(refused_blocks && !linear_live);
 /* A later launch: the postcard loads while the heap is fragmented. */
 begin();position=0;fragmented=true;
 assert(bb_save_state(postcard,false) && position==41);
 /* The same postcard saved over (its earlier copy is read and kept in the history first). */
 position=42;assert(bb_save_state(postcard,true));
 fragmented=false;position=43;assert(bb_save_state_end(BB_SLOT_CONTINUE,true));assert(bb_save_end(false));bb_save_settle();
 assert(!linear_live);
 /* Another launch: the "Continue?" check finds the point and it resumes while the heap is fragmented. */
 begin();position=0;fragmented=true;
 assert(bb_save_exists(BB_SLOT_CONTINUE));
 assert(bb_save_state(BB_SLOT_CONTINUE,false) && position==43);
 assert(bb_save_state(postcard,false) && position==42);
 fragmented=false;assert(bb_save_end(false));bb_save_settle();
 assert(!linear_live && linear_used>=4);
 /* Linear memory for one buffer only: the postcard's new state takes it, so the copy it replaces is
  * checked by streaming and the rotated copy moves into history. It loads back
  * with two (the state and the battery copy it restores). */
 char card[32];snprintf(card,sizeof(card),"game.state%u",postcard);
 begin();position=51;fragmented=true;linear_cap=1;
 assert(bb_save_state(postcard,true));
 position=0;linear_cap=2;assert(bb_save_state(postcard,false) && position==51);
 linear_cap=~0u;fragmented=false;assert(bb_save_end(false));bb_save_settle();
 hist_entry_t earlier[HIST_RING];
 int kept=history_list("test-test-unique",false,earlier,HIST_RING);
 assert(file_position(card)==51 && kept>=2 && !linear_live);
 assert(earlier[0].kind==HIST_SAVE && !strcmp(earlier[0].ext,".state1") && file_position(earlier[0].path)==42);
 assert(earlier[1].kind==HIST_SAVE && file_position(earlier[1].path)==41);
 /* No memory anywhere to check either copy: a Continue point whose current file is damaged (header
  * intact) never pushes the good backup out; the damaged one is set aside (.bad), bytes kept. */
 begin();position=98;assert(bb_save_state_end(BB_SLOT_CONTINUE,true));assert(bb_save_end(false));bb_save_settle();
 begin();position=77;assert(bb_save_state_end(BB_SLOT_CONTINUE,true));assert(bb_save_end(false));bb_save_settle();
 assert(file_position("game.state10")==77 && file_position("game.state10.bak")==98);
 corrupt_body("game.state10");
 /* First the streaming check cannot rewind a copy (EIO, no stream error): that is no verdict, so the
  * write changes nothing (both copies stay) and waits for a retry. The retry, still with no memory, checks
  * by streaming. */
 begin();position=71;fragmented=true;__atomic_store_n(&everywhere,true,__ATOMIC_RELEASE);
 __atomic_store_n(&rewind_fails,true,__ATOMIC_RELEASE);
 bb_save_state_end(BB_SLOT_CONTINUE,true);bb_save_end(false);bb_save_settle();
 __atomic_store_n(&rewind_fails,false,__ATOMIC_RELEASE);
 printf("rewind error: current %d backup %d set aside %d\n",file_position("game.state10"),file_position("game.state10.bak"),file_position("game.state10.bad"));
 assert(bb_save_final_failed());
 assert(file_position("game.state10")==77 && file_position("game.state10.bak")==98 && file_position("game.state10.bad")==-1);
 assert(bb_save_final_retry());
 __atomic_store_n(&everywhere,false,__ATOMIC_RELEASE);fragmented=false;bb_save_collect();
 printf("after: current %d backup %d set aside %d\n",file_position("game.state10"),file_position("game.state10.bak"),file_position("game.state10.bad"));
 assert(file_position("game.state10")==71);
 assert(file_position("game.state10.bak")==98);
 assert(file_position("game.state10.bad")==77);
 /* 100 Continue points in a row with no memory anywhere for a whole copy: the copies are checked
  * by streaming, each write rotates as usual, every write succeeds and no copy piles up as .bad.
  * Then the same with no check possible at all: the writes still rotate, as on trunk. */
 for(int pass=0;pass<2;pass++){
  for(int i=1;i<=100;i++){
   begin();if(pass)safe_set_stream_checks(NULL);
   position=(unsigned char)(pass*100+i);fragmented=true;__atomic_store_n(&everywhere,true,__ATOMIC_RELEASE);
   assert(bb_save_state_end(BB_SLOT_CONTINUE,true));bb_save_end(false);bb_save_settle();
   __atomic_store_n(&everywhere,false,__ATOMIC_RELEASE);fragmented=false;bb_save_collect();
   assert(file_position("game.state10")==pass*100+i);
   assert(file_position("game.state10.bak")==(i==1?(pass?100:71):pass*100+i-1));
  }
  assert(access("game.state10.bad2",F_OK)!=0);   /* only the damaged copy set aside above */
 }
 printf("Fragmented heap: postcard save, later-launch postcard load, overwrite, the Continue check and load "
        "used linear memory (%u buffers, %u heap blocks refused) and gave it back; a write with no memory to "
        "check kept the good backup and set only the damaged copy aside, and one the SD card could not rewind changed nothing; a "
        "postcard overwrite with one linear buffer rotated; 200 more points rotated with none set aside: PASS\n",linear_used,refused_blocks);
 return 0;
}
