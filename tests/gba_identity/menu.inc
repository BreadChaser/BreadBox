#include "question_text.h"
#include <pthread.h>

static unsigned stop_after, checked_bytes;
bool bb_slot_check_poll(unsigned done, unsigned total)
{
 assert(!safe_read_bound());
 assert(total && done<=total);
 polls++;
 if(total>1)checked_bytes=done;
 return !checking || (stop_after && done<stop_after);
}

static bool stop_worker_check(void *arg)
{
 unsigned *checks=arg;
 return ++*checks==3;
}

static void *worker_check(void *arg)
{
 unsigned checks=0;
 safe_set_read_cancel(stop_worker_check,&checks);
 assert(gba_saveid_earlier_saves(arg)==-1 && checks==3);
 safe_set_read_cancel(NULL,NULL);
 return NULL;
}

static void menu_wait(void)
{
 const char *file="Menu.zip";
 unsigned size=1024*1024;
 write_rom(file,true,size);
 for(unsigned late=0;late<=1;late++){
  checking=true;
  polls=checked_bytes=0;
  stop_after=late?3*size/4:0;
  assert(gba_saveid_earlier_saves(file)==BBP_EARLIER_CANCELLED);
  assert(polls && checked_bytes==stop_after);
  checking=false;
 }
 /* The mapped hash ends at 32 MiB. The remaining ZIP bytes must still poll Back. */
 zipFile z=zipOpen("Tail.zip",APPEND_STATUS_CREATE);
 assert(z && zipOpenNewFileInZip(z,"large.gba",NULL,NULL,0,NULL,0,NULL,Z_DEFLATED,1)==ZIP_OK);
 assert(zipWriteInFileInZip(z,rom,sizeof rom)==ZIP_OK && zipWriteInFileInZip(z,rom,8192)==ZIP_OK);
 assert(zipCloseFileInZip(z)==ZIP_OK && zipClose(z,NULL)==ZIP_OK);
 checking=true;
 polls=checked_bytes=0;
 stop_after=sizeof rom+4096;
 assert(gba_saveid_earlier_saves("Tail.zip")==BBP_EARLIER_CANCELLED && checked_bytes==stop_after);
 checking=false;
 gba_cart_id a,b;
 checked_bytes=polls=0;
 assert(gba_cart_menu_check(file,&a,false)==1 && checked_bytes==size);
 checked_bytes=polls=0;
 assert(gba_cart_menu_check(file,&b,false)==1 && !checked_bytes && !memcmp(a.digest,b.digest,sizeof a.digest));
 assert(gba_cart_menu_check(file,&b,true)==1 && checked_bytes==size);
 rom[4000]^=1;
 write_rom(file,true,size);
 rom[4000]^=1;
 checked_bytes=0;
 assert(gba_cart_menu_check(file,&b,false)==1 && checked_bytes==size && memcmp(a.digest,b.digest,sizeof a.digest));
 unsigned menu_polls=polls;
 char worker_rom[]="Menu.zip";
 pthread_t worker;
 assert(!pthread_create(&worker,NULL,worker_check,worker_rom));
 assert(!pthread_join(worker,NULL) && polls==menu_polls);
 puts("GBA menu: first draw, early and late Back without writes, warm reopen, launch and changed ZIP pass");
 puts("GBA worker: cancel ends the read without polling the menu");
}
