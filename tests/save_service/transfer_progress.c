#define main save_service_main
#include "check.c"
#undef main
#include <pthread.h>
#include <dirent.h>
#include "postcard_files.h"

#define LARGE_BYTES 4505600u
static size_t max_read;
static unsigned reads;
static bool check_retirement, removed_backup, saw_remove_tick;
static char oldest[SAFE_PATH_CAP];
static unsigned before_remove;
static pthread_t main_thread;

static void check_remove_tick(void)
{
 if(check_retirement && removed_backup && !saw_remove_tick){
  assert(!pthread_equal(main_thread,pthread_self()));
  assert(safe_worker_progress()-before_remove==1);
  saw_remove_tick=true;
 }
}

struct dirent *__real_readdir(DIR *);
struct dirent *__wrap_readdir(DIR *dir)
{
 check_remove_tick();
 return __real_readdir(dir);
}

size_t __real_fread(void *,size_t,size_t,FILE *);
size_t __wrap_fread(void *data,size_t size,size_t count,FILE *file)
{
 size_t bytes=size*count;
 if(bytes>max_read)max_read=bytes;
 reads++;
 return __real_fread(data,size,count,file);
}

int __real_remove(const char *);
int __wrap_remove(const char *path)
{
 check_remove_tick();
 if(!check_retirement || strcmp(path,oldest))return __real_remove(path);
 assert(!pthread_equal(main_thread,pthread_self()));
 before_remove=safe_worker_progress();
 int rc=__real_remove(path);
 assert(rc==0);
 removed_backup=true;
 return rc;
}

size_t __real_fwrite(const void *,size_t,size_t,FILE *);
size_t __wrap_fwrite(const void *data,size_t size,size_t count,FILE *file)
{
 check_remove_tick();
 return __real_fwrite(data,size,count,file);
}

static void *no_buffer(size_t size)
{
 (void)size;
 return NULL;
}

static void transfers(void)
{
 safe_format_t fmt={.size=LARGE_BYTES};
 unsigned char *data=malloc(fmt.size);
 assert(data);
 for(size_t i=0;i<fmt.size;i++)data[i]=(unsigned char)i;
 assert(safe_write("large.sta",&fmt,data,true));
 assert(!safe_copy_stage("large.sta","large.sta",fmt.size));
 assert(safe_verify("large.sta",data,fmt.size));
 assert(!safe_copy_stage("large.sta","private.stage",fmt.size-1));
 assert(safe_verify("large.sta",data,fmt.size));
 assert(!unlink("private.stage"));
 safe_track_job(SAFE_WRITER_LATER,true);
 unsigned before=safe_worker_progress();
 reads=0;max_read=0;
 safe_info_t info;
 void *loaded=safe_load("large.sta",&fmt,0,&info);
 assert(loaded && info.bytes==fmt.size && !memcmp(loaded,data,fmt.size));
 assert(reads>1 && max_read<=262144);
 assert(safe_worker_progress()-before==LARGE_BYTES);
 safe_release(loaded);

 void *scratch=malloc(131072);
 assert(scratch);
 before=safe_worker_progress();
 reads=0;max_read=0;
 assert(safe_verify_in("large.sta",data,fmt.size,scratch,131072));
 assert(reads>1 && max_read<=131072);
 assert(safe_worker_progress()-before==LARGE_BYTES);
 free(scratch);

 before=safe_worker_progress();
 reads=0;max_read=0;
 memset(data,0,fmt.size);
 assert(safe_read_exact("large.sta",data,fmt.size)==SAFE_NAME_PRESENT);
 assert(reads==1 && max_read==fmt.size);
 assert(safe_worker_progress()-before==LARGE_BYTES);
 for(size_t i=0;i<fmt.size;i++)assert(data[i]==(unsigned char)i);

 safe_set_buffers(no_buffer,NULL);
 before=safe_worker_progress();
 assert(postcard_preserve_unverified("large.sta",&fmt,"archive",".sta"));
 /* Source + staging on both passes. Directory walking can also tick. */
 assert(safe_worker_progress()-before>=4*LARGE_BYTES);
 safe_set_buffers(NULL,NULL);
 safe_track_job(SAFE_WRITER_LATER,false);
 free(data);
}

static void deferred_whole(void)
{
 bb_later_file file={.path="large.sta"};
 reads=0;max_read=0;
 bb_later_read(BB_JOB_ROOM_READ,&file);
 assert(bb_later_wait(&file));
 bb_save_settle();
 assert(file.size==LARGE_BYTES && reads>1 && max_read<=262144);
 const unsigned char *data=file.buf;
 for(size_t i=0;i<file.size;i++)assert(data[i]==(unsigned char)i);
 free(file.buf);
}

static void streamed_state(void)
{
 begin();
 position=17;
 assert(bb_save_state(BB_SLOT_CONTINUE,true));
 /* safe_stat validates a temporary candidate through the registered stream
  * checker when it cannot allocate a whole copy. */
 assert(!rename("game.state10","game.state10.tmp"));
 safe_set_buffers(no_buffer,NULL);
 safe_track_job(SAFE_WRITER_LATER,true);
 unsigned before=safe_worker_progress();
 assert(bb_save_exists(BB_SLOT_CONTINUE));
 assert(safe_worker_progress()-before==28+16+128);
 safe_track_job(SAFE_WRITER_LATER,false);
 safe_set_buffers(NULL,NULL);
 assert(bb_save_end(false));
}

static void battery_retirement(void)
{
 history_set_root("battery-history");
 begin();
 memset(ram,0x31,128);
 assert(bb_save_flush());
 for(unsigned i=0;i<HIST_RING;i++)
  assert(history_add("test-test-unique",HIST_SAVE,".sav",ram,128));
 hist_entry_t entries[HIST_RING];
 assert(history_list("test-test-unique",false,entries,HIST_RING)==HIST_RING);
 snprintf(oldest,sizeof(oldest),"%s",entries[HIST_RING-1].path);
 assert(!access(oldest,F_OK));

 memset(ram,0x42,128);
 unsigned before=safe_worker_progress();
 check_retirement=true;
 assert(bb_save_flush());
 check_retirement=false;
 assert(removed_backup && saw_remove_tick && access(oldest,F_OK)!=0);
 assert(safe_worker_progress()-before>128);
 disk(0x42);
 assert(bb_save_end(false));
}

int main(int argc,char **argv)
{
 assert(argc==2 && !chdir(argv[1]));
 main_thread=pthread_self();
 history_set_root("history");
 transfers();
 deferred_whole();
 streamed_state();
 battery_retirement();
 puts("Progress from chunked loads, verification, raw postcard copies, streamed states and battery backup retirement PASS");
 return 0;
}
