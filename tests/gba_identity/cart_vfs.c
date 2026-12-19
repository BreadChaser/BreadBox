#include "gba_cart_vfs.h"
#include "libretro.h"
#include <assert.h>
#include <dirent.h>
#include <fcntl.h>
#include <minizip/zip.h>
#include <time.h>
#include <zlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define TRACE_CART
time_t __wrap_time(time_t *t){time_t now=1765000000;if(t)*t=now;return now;}
#include "../common/launch_trace.h"
int __real_stat(const char *,struct stat *);
int __wrap_stat(const char *p,struct stat *st){trace_op("stat %s",p);return trace_stat(__real_stat(p,st),st);}
int __real_open(const char *,int,...);
int __wrap_open(const char *p,int flags,...)
{
    trace_op("open %s %d",p,flags);
    mode_t m=0;
    if(flags&O_CREAT){va_list a;va_start(a,flags);m=va_arg(a,int);va_end(a);}
    return __real_open(p,flags,m);
}
static unsigned opens, closes, reads, seeks;
static size_t read_bytes, fail_after;
static unsigned sample_reads;
static size_t sampled_bytes;
static unsigned progress_calls, last_progress;
static unsigned resident_releases;
static bool small_buffer_only;
unsigned gpsp_gamepak_buffer_count;
FILE *__real_fopen(const char *,const char *);
int __real_fclose(FILE *);
size_t __real_fread(void *,size_t,size_t,FILE *);
int __real_fseek(FILE *,long,int);
ssize_t __real_read(int,void *,size_t);
void *__real_malloc(size_t);
void *__wrap_malloc(size_t size)
{ return small_buffer_only && size>256*1024 ? NULL : __real_malloc(size); }
FILE *__wrap_fopen(const char *path,const char *mode)
{ trace_op("%s %s",mode,path);opens++;return __real_fopen(path,mode); }
int __wrap_fclose(FILE *file)
{ trace_op("close");closes++;return __real_fclose(file); }
size_t __wrap_fread(void *bytes,size_t size,size_t count,FILE *file)
{
    reads++;
    if(fail_after && read_bytes>=fail_after)return 0;
    size_t got=__real_fread(bytes,size,count,file);
    trace_bytes("fread",bytes,got*size);
    read_bytes+=got*size;
    return got;
}
int __wrap_fseek(FILE *file,long offset,int whence)
{ trace_op("seek %ld %d",offset,whence);seeks++;return __real_fseek(file,offset,whence); }
ssize_t __wrap_read(int fd,void *bytes,size_t size)
{
    sample_reads++;
    ssize_t got=__real_read(fd,bytes,size);
    if(got>0)trace_bytes("read",bytes,got);
    if(got>0)sampled_bytes+=(size_t)got;
    return got;
}

/* These calls must go through the stdio-backed adapter for the test ROM. */
struct retro_vfs_file_handle *gpsp_retro_vfs_file_open_impl(const char *path,unsigned mode,unsigned hints)
{ (void)path;(void)mode;(void)hints;assert(0); }
int gpsp_retro_vfs_file_close_impl(struct retro_vfs_file_handle *file)
{ (void)file;assert(0); }
int64_t gpsp_retro_vfs_file_size_impl(struct retro_vfs_file_handle *file)
{ (void)file;assert(0); }
int64_t gpsp_retro_vfs_file_seek_impl(struct retro_vfs_file_handle *file,int64_t offset,int where)
{ (void)file;(void)offset;(void)where;assert(0); }
int64_t gpsp_retro_vfs_file_read_impl(struct retro_vfs_file_handle *file,void *bytes,uint64_t count)
{ (void)file;(void)bytes;(void)count;assert(0); }

/* gba_cart_launch.c's entry points (declared only for the console build in gba_cart_vfs.h). */
void gba_cart_launch_begin(const char *source, const char *path, const gba_cart_id *expected,
                           bool cache_hit, bool (*progress)(unsigned, unsigned));
void gba_cart_launch_end(void);
bool gba_cart_launch_identify(const char *path, gba_cart_id *);
/* Stand-ins for what gba_cart_launch.c (the caller under test) calls on the console. */
unsigned bb_heap_available(void) { return 64u*1024*1024; }
void *linearAlloc(size_t bytes) { (void)bytes; return NULL; }
void linearFree(void *p) { (void)p; }
size_t linearSpaceFree(void) { return 0; }
unsigned long long osGetTime(void) { return 0; }
void log_printf(const char *format,...) { (void)format; }
bool gba_launch_progress_peers(unsigned done,unsigned total) { (void)done;(void)total;return true; }
bool gba_launch_progress_copy(unsigned done,unsigned total) { (void)done;(void)total;return true; }
void gba_legacy_continue_forget(void) {}
void gpsp_filestream_vfs_init(const struct retro_vfs_interface_info *info) { (void)info; }

static void release_resident(void)
{
    resident_releases++;
    gba_cart_vfs_finish();
}

static void check(const char *path,unsigned count,bool small_buffer)
{
    static unsigned char resident[4][1024*1024], copy[1024*1024];
    unsigned char *buffers[] = {resident[0],resident[1],resident[2],resident[3]};
    gba_cart_id disk,stream;
    assert(gba_cart_identify(path,&disk));
    opens=closes=reads=seeks=read_bytes=0;
    gpsp_gamepak_buffer_count=0;
    resident_releases=0;
    small_buffer_only=small_buffer;
    assert(gba_cart_vfs_prepare(path,buffers,count,sizeof(resident[0]),&stream,release_resident,NULL));
    small_buffer_only=false;
    assert(!memcmp(&disk,&stream,sizeof(disk)) && read_bytes==stream.size && opens==1 && !seeks);
    size_t tail=stream.size-count*sizeof(resident[0]);
    unsigned chunk=(small_buffer?256u:1024u)*1024;
    assert(reads==count+(tail+chunk-1)/chunk);
    unsigned before=reads;seeks=0;
    struct retro_vfs_interface_info info={.required_interface_version=2};
    gba_cart_vfs_interface(&info);
    struct retro_vfs_file_handle *file=info.iface->open(path,RETRO_VFS_FILE_ACCESS_READ,0);
    assert(file && opens==1 && info.iface->size(file)==stream.size);
    gpsp_gamepak_buffer_count=count;
    assert(info.iface->read(file,copy,sizeof(copy))==sizeof(copy) && !memcmp(copy,resident[0],sizeof(copy)));
    for(unsigned i=1;i<count;i++) {
        assert(!resident_releases);
        assert(info.iface->read(file,copy,sizeof(copy))==sizeof(copy));
        assert(!memcmp(copy,resident[i],sizeof(copy)));
    }
    assert(resident_releases==1 && reads==before && seeks==1);
    assert(info.iface->tell(file)==(int64_t)(count*sizeof(copy)));
    seeks=0;
    assert(!closes);
    assert(info.iface->seek(file,0,SEEK_SET)==0);
    assert(info.iface->read(file,copy,sizeof(copy))==sizeof(copy) && !memcmp(copy,resident[0],sizeof(copy)));
    assert(reads==before+1 && seeks==1 && !info.iface->close(file) && closes==1);
    fail_after=sizeof(copy);read_bytes=0;
    assert(!gba_cart_vfs_prepare(path,buffers,count,sizeof(resident[0]),&stream,NULL,NULL) && closes==2);
    fail_after=0;
}

static bool progress(unsigned bytes,unsigned size)
{
    assert(bytes<=size && bytes>=last_progress);
    last_progress=bytes;
    progress_calls++;
    return true;
}

/* The dev host's identity cache may answer an identify without reading the
 * cartridge; the launch check must not take that shortcut here. */
static void identity_cache_clear(void)
{
    const char *dir=BBP_CACHE_DIR "/gba-id";
    DIR *d=opendir(dir);
    if(!d)return;
    struct dirent *e;
    while((e=readdir(d)))if(strstr(e->d_name,".crc-fletcher64")){
        char file[512];snprintf(file,sizeof(file),"%s/%s",dir,e->d_name);assert(!remove(file));
    }
    closedir(d);
}

static void launch_cache(void)
{
    const char *name="small.gba",*prepared;
    gba_cart_id cold,warm;
    bool hit;
    trace_start();
    assert(gba_cart_prepare_verified(name,&prepared,&cold,&hit,progress)==GBA_CART_OK && !hit);
    assert(!strcmp(name,prepared) && !progress_calls);
    assert(gba_cart_vfs_prepare(name,NULL,0,1024*1024,&cold,NULL,progress));
    assert(progress_calls>1 && last_progress==cold.size);
    gba_cart_vfs_finish();
    trace_end("raw",
      "54722b7c34a3ca9975c96cd2f8a991e7365543593fd173a1c82a54917aa4fb06",
      "6a0bc58cdce943214d4654502f0edd599c3b27f65f9b3b5e9d05aa9a13db1846");
    gba_cart_remember(name,&cold);
    identity_cache_clear();
    opens=read_bytes=progress_calls=sample_reads=sampled_bytes=0;
    /* Only preparation can use the sampled hint. */
    assert(gba_cart_prepare_verified(name,&prepared,&warm,&hit,progress)==GBA_CART_OK && hit && !memcmp(&warm,&cold,sizeof(cold)));
    assert(!strcmp(name,prepared) && !progress_calls && read_bytes<4096);
    opens=read_bytes=progress_calls=sample_reads=sampled_bytes=0;
    assert(gba_cart_cached_for_launch(name,&warm) && !memcmp(&warm,&cold,sizeof(cold)));
    assert(!read_bytes && cold.size==4u*1024*1024 && sample_reads==11 && sampled_bytes==11*4096);
    FILE *f=fopen(name,"r+b");
    assert(f && !fseek(f,400,SEEK_SET) && fputc(67,f)==67 && !fclose(f));
    assert(!gba_cart_cached_for_launch(name,&warm));
    /* The hint cannot see a same-size, same-time edit between windows. */
    assert(gba_cart_identify(name,&warm));
    gba_cart_remember(name,&warm);
    struct stat before;assert(!stat(name,&before));
    f=fopen(name,"r+b");
    assert(f && !fseek(f,1000000,SEEK_SET) && fputc(89,f)==89 && !fclose(f));
    struct timespec times[]={before.st_atim,before.st_mtim};
    assert(!utimensat(AT_FDCWD,name,times,0));
    assert(gba_cart_prepare_verified(name,&prepared,&cold,&hit,progress)==GBA_CART_OK && hit);
    gba_cart_id staged;
    last_progress=progress_calls=0;
    assert(gba_cart_vfs_prepare(name,NULL,0,1024*1024,&staged,NULL,progress));
    gba_cart_vfs_finish();
    assert(memcmp(staged.digest,warm.digest,sizeof(staged.digest))!=0);
    gba_cart_id launched;
    gba_cart_launch_begin(name,prepared,&cold,hit,NULL);
    assert(gba_cart_launch_identify(name,&launched));
    assert(!memcmp(staged.digest,launched.digest,sizeof(staged.digest)));
    gba_cart_launch_end();
}

static void paged_reads(void)
{
    static unsigned char expected[1024*1024], actual[sizeof(expected)];
    const char *path="small.gba";
    const unsigned bytes=4*sizeof(expected);
    FILE *file=fopen(path,"rb");
    assert(file && fread(expected,1,sizeof(expected),file)==sizeof(expected) && !fclose(file));
    gba_cart_id cart;
    assert(gba_cart_vfs_prepare(path,NULL,0,sizeof(expected),&cart,NULL,NULL));
    gpsp_gamepak_buffer_count=0;
    struct retro_vfs_interface_info info={0};
    gba_cart_vfs_interface(&info);
    struct retro_vfs_file_handle *rom=info.iface->open(path,RETRO_VFS_FILE_ACCESS_READ,0);
    assert(rom && info.iface->size(rom)==bytes);
    gpsp_gamepak_buffer_count=4;
    unsigned prior=reads;
    assert(info.iface->read(rom,actual,sizeof(actual))==sizeof(actual));
    assert(reads==prior+1 && !memcmp(expected,actual,sizeof(actual)));
    assert(info.iface->seek(rom,512,SEEK_SET)==512);
    assert(info.iface->read(rom,actual,32768)==32768 && !memcmp(expected+512,actual,32768));
    assert(info.iface->tell(rom)==512+32768);
    assert(info.iface->seek(rom,-8,SEEK_END)==bytes-8);
    assert(info.iface->read(rom,actual,32)==8 && info.iface->read(rom,actual,32)==0);
    assert(info.iface->close(rom)==0);
    gba_cart_vfs_finish();
    gpsp_gamepak_buffer_count=0;
    assert(gba_cart_vfs_prepare(path,NULL,0,sizeof(expected),&cart,NULL,NULL));
    unsigned prior_opens=opens, prior_closes=closes, prior_reads=reads;
    prior=sample_reads;
    rom=info.iface->open(path,RETRO_VFS_FILE_ACCESS_READ,0);
    assert(rom && info.iface->size(rom)==bytes);
    gpsp_gamepak_buffer_count=1;
    assert(info.iface->read(rom,actual,sizeof(actual))==sizeof(actual));
    assert(sample_reads==prior && reads==prior_reads+1 && !memcmp(expected,actual,sizeof(actual)));
    assert(opens==prior_opens && closes==prior_closes);
    assert(info.iface->close(rom)==0);
    gba_cart_vfs_finish();
}

static void warm_zip(void)
{
    static unsigned char buffer[1024*1024];
    const char *path, *archive = "warm.zip";
    FILE *source=fopen("small.gba","rb");
    assert(source && fread(buffer,1,sizeof(buffer),source)==sizeof(buffer) && !fclose(source));
    zipFile zip=zipOpen(archive,APPEND_STATUS_CREATE);
    assert(zip && zipOpenNewFileInZip(zip,"game.gba",NULL,NULL,0,NULL,0,NULL,
                                     Z_DEFLATED,Z_DEFAULT_COMPRESSION)==ZIP_OK);
    for(unsigned i=0;i<16;i++) {
        assert(zipWriteInFileInZip(zip,buffer,sizeof(buffer))==ZIP_OK);
    }
    assert(zipCloseFileInZip(zip)==ZIP_OK && zipClose(zip,NULL)==ZIP_OK);

    gba_cart_id cold, warm;
    bool verified;
    trace_start();
    assert(gba_cart_prepare_verified(archive,&path,&cold,&verified,NULL)==GBA_CART_OK && !verified);
    gba_cart_remember(archive,&cold);
    gba_cart_remember(path,&cold);
    opens=read_bytes=sampled_bytes=0;
    assert(gba_cart_prepare_verified(archive,&path,&warm,&verified,NULL)==GBA_CART_OK && verified);
    assert(cold.size==16*sizeof(buffer) && !memcmp(&cold,&warm,sizeof(cold)));
    size_t preparation_bytes=read_bytes+sampled_bytes;
    assert(preparation_bytes<64*1024);
    gba_cart_id launched;
    gba_cart_launch_begin(archive,path,&warm,verified,NULL);
    assert(gba_cart_launch_identify(path,&launched));
    assert(!memcmp(cold.digest,launched.digest,sizeof(cold.digest)));
    gba_cart_launch_end();
    trace_end("zip",
      "ab609fcd0493af515ceaf0ea4a82c860fe4b5e7a64e80f20e0886285a85190a0",
      "6f8224d415204ee67379de32fbe6ed42a2cc59e061eda62864277279c2828bc9");

    /* The extracted copy can change between preparation and staging. */
    int fd=open(path,O_RDWR);
    unsigned char byte;
    assert(fd>=0 && pread(fd,&byte,1,1000000)==1);
    byte^=1;
    assert(pwrite(fd,&byte,1,1000000)==1 && !close(fd));
    gba_cart_launch_begin(archive,path,&warm,verified,NULL);
    assert(!gba_cart_launch_identify(path,&launched));
    gba_cart_launch_end();
    puts("GBA cached ZIP: accepted intact extraction and refused changed bytes");
}

static void warm_shrunk_rom(void)
{
    const char *path = "small.gba", *prepared;
    gba_cart_id disk, verified;
    bool hit;
    assert(gba_cart_identify(path,&disk));
    gba_cart_remember(path,&disk);
    assert(gba_cart_prepare_verified(path,&prepared,&verified,&hit,NULL)==GBA_CART_OK && hit);   /* a fresh hint is taken */
    assert(!strcmp(prepared,path));
    verified=disk;

    assert(!truncate(path,verified.size-8));
    assert(gba_cart_vfs_prepare(path,NULL,0,1024*1024,&disk,NULL,NULL));
    assert(disk.size==verified.size-8);
    gba_cart_vfs_finish();
    assert(!truncate(path,verified.size));
    gpsp_gamepak_buffer_count=4;
    assert(gba_cart_vfs_prepare(path,NULL,0,1024*1024,&disk,NULL,NULL));
    struct retro_vfs_interface_info info={0};
    gba_cart_vfs_interface(&info);
    struct retro_vfs_file_handle *rom=info.iface->open(path,RETRO_VFS_FILE_ACCESS_READ,0);
    assert(rom && !truncate(path,verified.size-8));
    assert(info.iface->seek(rom,-16,SEEK_END)==verified.size-16);
    unsigned char tail[16];
    memset(tail,0xa5,sizeof(tail));
    assert(info.iface->read(rom,tail,sizeof(tail))==8);
    assert(info.iface->tell(rom)==verified.size-8 && tail[8]==0xa5);
    assert(info.iface->read(rom,tail,sizeof(tail))==0 && !info.iface->close(rom));
    gba_cart_vfs_finish();
    assert(!truncate(path,verified.size));
}

/* A file can shrink after the sampled check and before staging. */
static void caller_refuses_warm(void)
{
    const char *name = "caller.gba", *prepared;
    gba_cart_id cold, expected, cart, now;
    bool hit;
    FILE *in = fopen("small.gba","rb"), *out = fopen(name,"wb");
    assert(in && out);
    for (int c; (c = fgetc(in)) != EOF;) fputc(c,out);
    fclose(in);
    assert(!fclose(out));
    assert(gba_cart_identify(name,&cold));
    gba_cart_remember(name,&cold);
    assert(gba_cart_prepare_verified(name,&prepared,&expected,&hit,NULL)==GBA_CART_OK && hit);
    /* even an unchanged file is fully checked */
    gba_cart_launch_begin(name,prepared,&expected,hit,NULL);
    read_bytes = 0;
    assert(gba_cart_launch_identify(name,&cart) && !memcmp(&cart,&cold,sizeof(cold)) && read_bytes >= cold.size);
    gba_cart_launch_end();
    /* the file shrank after the sampled check, before the open: the new size is authoritative */
    assert(!truncate(name,cold.size - 8));
    gba_cart_launch_begin(name,prepared,&expected,hit,NULL);
    read_bytes = 0;
    assert(gba_cart_launch_identify(name,&cart));
    assert(read_bytes >= cold.size - 8);                            /* it was read in full ... */
    assert(gba_cart_identify(name,&now) && now.size == cold.size - 8 && !memcmp(cart.digest,now.digest,sizeof(now.digest)));
    assert(memcmp(cart.digest,cold.digest,sizeof(cold.digest)) != 0);   /* ... and the launch runs under what it is now */
    gba_cart_launch_end();
    assert(!remove(name));
}

int main(void)
{
    check("a/Clash.gba",4,false);
    check("a/Clash.gba",4,true);
    check("small.gba",4,false);
    launch_cache();
    paged_reads();
    warm_zip();
    warm_shrunk_rom();
    caller_refuses_warm();
    /* The VFS reports only the mapped portion to gpSP on first launch. */
    FILE *f=fopen("small.gba","r+b");
    assert(f && !fseek(f,GBA_CART_MAX_BYTES+1130,SEEK_SET) && fputc(7,f)==7 && !fclose(f));
    check("small.gba",4,false);
    puts("GBA gpSP consumes the verified resident bytes without reopening or reading them twice");
}
