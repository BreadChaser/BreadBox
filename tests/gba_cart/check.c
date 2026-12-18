#define _GNU_SOURCE
#include "gba_cart.h"
#include "gba_spine_publisher.h"
#include <minizip/zip.h>
#include <minizip/unzip.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <utime.h>
#include <dirent.h>
#include <errno.h>
#include <sys/resource.h>

static const unsigned char logo[156] = {
  0x24,0xff,0xae,0x51,0x69,0x9a,0xa2,0x21,0x3d,0x84,0x82,0x0a,0x84,0xe4,0x09,0xad,0x11,0x24,0x8b,0x98,0xc0,0x81,0x7f,0x21,0xa3,0x52,0xbe,0x19,0x93,0x09,0xce,0x20,0x10,0x46,0x4a,0x4a,0xf8,0x27,0x31,0xec,0x58,0xc7,0xe8,0x33,0x82,0xe3,0xce,0xbf,0x85,0xf4,0xdf,0x94,0xce,0x4b,0x09,0xc1,0x94,0x56,0x8a,0xc0,0x13,0x72,0xa7,0xfc,0x9f,0x84,0x4d,0x73,0xa3,0xca,0x9a,0x61,0x58,0x97,0xa3,0x27,0xfc,0x03,0x98,0x76,0x23,0x1d,0xc7,0x61,0x03,0x04,0xae,0x56,0xbf,0x38,0x84,0x00,0x40,0xa7,0x0e,0xfd,0xff,0x52,0xfe,0x03,0x6f,0x95,0x30,0xf1,0x97,0xfb,0xc0,0x85,0x60,0xd6,0x80,0x25,0xa9,0x63,0xbe,0x03,0x01,0x4e,0x38,0xe2,0xf9,0xa2,0x34,0xff,0xbb,0x3e,0x03,0x44,0x78,0x00,0x90,0xcb,0x88,0x11,0x3a,0x94,0x65,0xc0,0x7c,0x63,0x87,0xf0,0x3c,0xaf,0xd6,0x25,0xe4,0x8b,0x38,0x0a,0xac,0x72,0x21,0xd4,0xf8,0x07
};
static unsigned char rom[4096];
static size_t read_bytes;
/* The identity sampler only hashes short windows. A full member already has
 * its CRC checked by minizip, so it must not be checksummed again here. */
static size_t bulk_crc_bytes;
uLong __real_crc32(uLong, const Bytef *, uInt);
uLong __wrap_crc32(uLong crc, const Bytef *bytes, uInt count)
{
    if (count >= 32768) bulk_crc_bytes += count;
    return __real_crc32(crc, bytes, count);
}
static ino_t sparse_inode;
static dev_t sparse_device;
static off_t sparse_size;
static bool collide_extracted_identity;
int __real_stat(const char *, struct stat *);
int __real_fstat(int, struct stat *);
static int sparse_stat(int result, struct stat *st)
{
    if (!result && sparse_size && st->st_ino==sparse_inode && st->st_dev==sparse_device)
        st->st_size=sparse_size;
    return result;
}
static int extracted_stat(int result, struct stat *st, const char *path)
{
    size_t n=strlen(path);
    if(!result && collide_extracted_identity && strstr(path,GBA_CART_CACHE_DIR "/") &&
       n>=4 && !strcmp(path+n-4,".gba")) {
        /* A deleted extraction's inode and coarse timestamps can be reused. */
        st->st_ino=97;
        st->st_ctim=(struct timespec){123,1};
        st->st_mtim=(struct timespec){123,1};
    }
    return sparse_stat(result,st);
}
int __wrap_stat(const char *path, struct stat *st)
{
    return extracted_stat(__real_stat(path,st),st,path);
}
int __wrap_fstat(int fd, struct stat *st)
{
    char link[64],path[1024]="";
    if(collide_extracted_identity) {
        snprintf(link,sizeof(link),"/proc/self/fd/%d",fd);
        ssize_t n=readlink(link,path,sizeof(path)-1);
        if(n>=0)path[n]=0;
    }
    return extracted_stat(__real_fstat(fd,st),st,path);
}
size_t __real_fread(void *,size_t,size_t,FILE *);
size_t __wrap_fread(void *p,size_t n,size_t count,FILE *f)
{ size_t got=__real_fread(p,n,count,f);read_bytes+=n*got;return got; }
/* The optional extraction buffers must leave room for a successful first inflater read. */
#define EXTRACT 262144u
#define ARCHIVE_BUFFER 131072u
static size_t largest_buffer;
static off_t reserved;
static uint64_t member_bytes, bytes_before_archive_buffer, bytes_before_write_buffer;
static FILE *buffered;static bool refuse_buffer,short_write,fail_close,buffer_seen;
static bool refuse_archive_buffer, fail_archive_read, archive_read_failed;
static unsigned archive_seeks, archive_buffers, archive_bulk_reads;
static seek64_file_func stdio_seek;
static read_file_func stdio_read;
void __real_fill_fopen64_filefunc(zlib_filefunc64_def *);
static long count_archive_seek(voidpf opaque, voidpf stream, ZPOS64_T offset, int origin)
{
    archive_seeks++;
    return stdio_seek(opaque,stream,offset,origin);
}
static uLong read_archive(voidpf opaque, voidpf stream, void *data, uLong size)
{
    if (size == ARCHIVE_BUFFER) {
        archive_bulk_reads++;
        if (fail_archive_read && member_bytes >= EXTRACT) {
            archive_read_failed = true;
            errno = EIO;
            return 0;
        }
    }
    return stdio_read(opaque,stream,data,size);
}
void __wrap_fill_fopen64_filefunc(zlib_filefunc64_def *callbacks)
{
    __real_fill_fopen64_filefunc(callbacks);
    stdio_seek=callbacks->zseek64_file;
    stdio_read=callbacks->zread_file;
    callbacks->zseek64_file=count_archive_seek;
    callbacks->zread_file=read_archive;
}
int __real_setvbuf(FILE *,char *,int,size_t);
int __wrap_setvbuf(FILE *f,char *b,int mode,size_t n)
{
    int r=__real_setvbuf(f,b,mode,n);
    if(!r && mode==_IOFBF && n>largest_buffer){largest_buffer=n;buffered=f;}
    return r;
}
int __real_ftruncate(int,off_t);
int __wrap_ftruncate(int fd,off_t n){int r=__real_ftruncate(fd,n);if(!r && n>reserved)reserved=n;return r;}
void *__real_malloc(size_t);
void *__wrap_malloc(size_t n)
{
    if (n == EXTRACT && !buffer_seen) {
        buffer_seen = true;
        bytes_before_write_buffer = member_bytes;
        if (refuse_buffer) return NULL;
    }
    if (n == ARCHIVE_BUFFER) {
        archive_buffers++;
        bytes_before_archive_buffer = member_bytes;
        if (refuse_archive_buffer) return NULL;
    }
    return __real_malloc(n);
}
int __real_unzReadCurrentFile(unzFile, void *, unsigned);
int __wrap_unzReadCurrentFile(unzFile zip, void *data, unsigned bytes)
{
    int count=__real_unzReadCurrentFile(zip,data,bytes);
    if(count>0)member_bytes+=(unsigned)count;
    return count;
}
size_t __real_fwrite(const void *,size_t,size_t,FILE *);
size_t __wrap_fwrite(const void *p,size_t n,size_t count,FILE *f)
{if(short_write && f==buffered && count>1){short_write=false;return __real_fwrite(p,n,count-1,f);}return __real_fwrite(p,n,count,f);}
int __real_fclose(FILE *);
int __wrap_fclose(FILE *f){bool fail=fail_close && f==buffered;int r=__real_fclose(f);if(fail){fail_close=false;buffered=NULL;return EOF;}return r;}
static unsigned cache_files(void)
{
    DIR *d=opendir(GBA_CART_CACHE_DIR);unsigned n=0;struct dirent *e;
    if(d){while((e=readdir(d)))if(e->d_name[0]!='.')n++;closedir(d);}
    return n;
}
static void clear_cache(void)
{
    DIR *d=opendir(GBA_CART_CACHE_DIR);struct dirent *e;char path[300];
    if(d){while((e=readdir(d)))if(e->d_name[0]!='.'){snprintf(path,sizeof(path),GBA_CART_CACHE_DIR "/%s",e->d_name);remove(path);}closedir(d);}
}


static void init_rom(void)
{
    memset(rom, 0, sizeof(rom));
    memcpy(rom+4,logo,sizeof(logo));
    for (unsigned i=0xa0;i<=0xbc;i++) rom[i]=(unsigned char)i;
    unsigned s=0;for(unsigned i=0xa0;i<=0xbc;i++)s+=rom[i];
    rom[0xbd]=(unsigned char)(-((int)s)-0x19);
}
static void zip_file(zipFile z,const char *name,const void *data,unsigned n)
{
    assert(zipOpenNewFileInZip(z,name,NULL,NULL,0,NULL,0,NULL,0,0)==ZIP_OK);
    assert(zipWriteInFileInZip(z,data,n)==ZIP_OK);
    assert(zipCloseFileInZip(z)==ZIP_OK);
}
static void write_zip(const char *path,int count,int corrupt)
{
    zipFile z=zipOpen(path,APPEND_STATUS_CREATE);assert(z);
    for(int i=0;i<count;i++) zip_file(z,i?"other.GBA":"folder/../safe.GbA",rom,sizeof(rom));
    assert(zipClose(z,NULL)==ZIP_OK);
    if(corrupt) {
        FILE *f=fopen(path,"r+b");assert(f);
        long payload=30+(long)strlen("folder/../safe.GbA");
        assert(fseek(f,payload+300,SEEK_SET)==0);int c=fgetc(f);assert(c!=EOF);
        assert(fseek(f,-1,SEEK_CUR)==0);fputc(c^0x40,f);fclose(f);
    }
}
static unsigned progress_calls;
static bool cancelled(unsigned bytes, unsigned total)
{
    assert(total==GBA_CART_MAX_BYTES);progress_calls++;
    return bytes<256*1024;
}
static void write_large_zip(const char *path, unsigned body, unsigned trailing, bool stored)
{
    zipFile z=zipOpen(path,APPEND_STATUS_CREATE);assert(z);
    assert(zipOpenNewFileInZip(z,"big.gba",NULL,NULL,0,NULL,0,NULL,stored?0:Z_DEFLATED,Z_DEFAULT_COMPRESSION)==ZIP_OK);
    unsigned char scratch[32768]={0};memcpy(scratch,rom,sizeof(rom));
    assert(zipWriteInFileInZip(z,scratch,sizeof(scratch))==ZIP_OK);memset(scratch,0,sizeof(scratch));
    for(unsigned i=1;i<body/sizeof(scratch);i++) assert(zipWriteInFileInZip(z,scratch,sizeof(scratch))==ZIP_OK);
    memset(scratch,0x45,sizeof(scratch));
    if(trailing)assert(zipWriteInFileInZip(z,scratch,trailing)==ZIP_OK);
    assert(zipCloseFileInZip(z)==ZIP_OK);assert(zipClose(z,NULL)==ZIP_OK);
}

static void check_archive_read_error(void)
{
    const char *path = "read-error.zip", *out;
    gba_cart_id digest;
    bool hit;
    write_large_zip(path, 2 * EXTRACT, 0, true);
    clear_cache();
    member_bytes = 0;
    fail_archive_read = true;
    assert(gba_cart_prepare_verified(path,&out,&digest,&hit,NULL)==GBA_CART_CORRUPT);
    assert(archive_read_failed && member_bytes>=EXTRACT && member_bytes<2*EXTRACT);
    assert(!out && !hit && !digest.size && !cache_files());
    fail_archive_read = false;
    assert(gba_cart_prepare_verified(path,&out,&digest,&hit,NULL)==GBA_CART_OK);
    assert(out && !hit && digest.size==2*EXTRACT && cache_files()==2);
}

static void put_le(unsigned char *out, uint64_t value, unsigned bytes)
{
    for(unsigned i=0;i<bytes;i++)out[i]=(unsigned char)(value>>(8*i));
}

static void write_zip64_claim(const char *path)
{
    /* A valid stored header with a ZIP64 size field. The data-descriptor flag makes the central
     * directory authoritative despite the small local size: the scanner must reject the claimed 4 GiB without extraction. */
    const char name[]="big.gba";
    unsigned char local[30]={0}, central[46]={0}, extra[12]={0}, end[22]={0};
    unsigned name_bytes=sizeof(name)-1;
    uLong crc=crc32(0,rom,sizeof(rom));
    put_le(local,0x04034b50,4);
    put_le(local+4,45,2);
    put_le(local+6,8,2);
    put_le(local+14,crc,4);
    put_le(local+18,sizeof(rom),4);
    put_le(local+22,sizeof(rom),4);
    put_le(local+26,name_bytes,2);

    put_le(central,0x02014b50,4);
    put_le(central+4,45,2);
    put_le(central+6,45,2);
    put_le(central+8,8,2);
    put_le(central+16,crc,4);
    put_le(central+20,sizeof(rom),4);
    put_le(central+24,UINT32_MAX,4);
    put_le(central+28,name_bytes,2);
    put_le(central+30,sizeof(extra),2);
    put_le(extra,1,2);
    put_le(extra+2,8,2);
    put_le(extra+4,UINT64_C(1)<<32,8);
    put_le(end,0x06054b50,4);
    put_le(end+8,1,2);
    put_le(end+10,1,2);
    put_le(end+12,sizeof(central)+name_bytes+sizeof(extra),4);
    put_le(end+16,sizeof(local)+name_bytes+sizeof(rom),4);
    FILE *f=fopen(path,"wb");assert(f);
    assert(fwrite(local,sizeof(local),1,f)==1 && fwrite(name,name_bytes,1,f)==1);
    assert(fwrite(rom,sizeof(rom),1,f)==1);
    assert(fwrite(central,sizeof(central),1,f)==1 && fwrite(name,name_bytes,1,f)==1);
    assert(fwrite(extra,sizeof(extra),1,f)==1 && fwrite(end,sizeof(end),1,f)==1 && !fclose(f));
}

static void check_rom_window_limits(const gba_cart_id *prefix)
{
    const char *out=NULL;
    const char *path="sparse.gba";
    FILE *f=fopen(path,"wb");assert(f);
    assert(fwrite(rom,1,sizeof(rom),f)==sizeof(rom) && !fclose(f));
    struct rlimit file_limit;
    assert(!getrlimit(RLIMIT_FSIZE,&file_limit));
    uint64_t lengths[]={GBA_CART_MAX_BYTES+1,UINT64_C(1)<<32};
    for(unsigned i=0;i<sizeof(lengths)/sizeof(*lengths);i++) {
        if (lengths[i]<=file_limit.rlim_cur) {
            assert(!truncate(path,(off_t)lengths[i]));
        } else {
            /* CI limits file sizes to bound test logs. Serve the actual 32 MiB
             * prefix and simulate stat's size for its unread sparse tail. */
            assert(!truncate(path,GBA_CART_MAX_BYTES+1));
            struct stat st;
            assert(!stat(path,&st));
            sparse_inode=st.st_ino;
            sparse_device=st.st_dev;
            sparse_size=(off_t)lengths[i];
        }
        gba_cart_id id;
        assert(gba_cart_prepare(path,&out)==GBA_CART_OK);
        assert(gba_cart_identify(out,&id) && !memcmp(&id,prefix,sizeof(id)));
        sparse_size=0;
    }
    assert(!remove(path));

    write_zip64_claim("huge.zip");
    unzFile archive=unzOpen64("huge.zip");assert(archive);
    unz_file_info64 info;
    assert(unzGetCurrentFileInfo64(archive,&info,NULL,0,NULL,0,NULL,0)==UNZ_OK);
    /* Old LP64 minizip exposes the 32-bit sentinel instead of resolving the
     * ZIP64 extra field. Both values must exceed the archive limit. */
    assert((info.uncompressed_size==(UINT64_C(1)<<32) ||
            info.uncompressed_size==UINT32_MAX) && unzClose(archive)==UNZ_OK);
    unsigned char h[192];
    assert(!gba_cart_header("huge.zip",h));
    assert(!gba_cart_catalog_header("huge.zip",h));
    assert(gba_cart_prepare("huge.zip",&out)==GBA_CART_ARCHIVE_TOO_LARGE);

    /* A real, bound-exceeding deflated ROM remains visible so the player
     * can see the limit, without inflating more than the header at scan. */
    write_large_zip("too-big.zip",512u*1024*1024,1,false);
    assert(!gba_cart_header("too-big.zip",h));
    member_bytes=0;
    assert(gba_cart_catalog_header("too-big.zip",h) && member_bytes==sizeof(h));
    assert(gba_cart_prepare("too-big.zip",&out)==GBA_CART_ARCHIVE_TOO_LARGE);
    assert(strstr(gba_cart_error(GBA_CART_ARCHIVE_TOO_LARGE),"512 MiB"));
}


static void check_warm_extraction(const char *path, const char *extracted,
                                  const gba_cart_id *original, uint64_t max_member_bytes)
{
    char copy[200];
    assert(snprintf(copy,sizeof(copy),"%s",extracted)<(int)sizeof(copy));
    gba_cart_remember(path,original);
    gba_cart_remember(copy,original);
    gba_cart_id id;
    bool hit;
    const char *out;
    member_bytes=read_bytes=0;
    assert(gba_cart_prepare_verified(path,&out,&id,&hit,NULL)==GBA_CART_OK && hit);
    assert(member_bytes==max_member_bytes && read_bytes<2048 &&
           !memcmp(&id,original,sizeof(id)));
    printf("%s warm launch: %llu ZIP member bytes, %zu bytes via fread\n",
           path,(unsigned long long)member_bytes,read_bytes);
}

static void put_file(const char *path,const unsigned char *data,size_t n)
{
    FILE *f=fopen(path,"wb");assert(f && fwrite(data,1,n,f)==n && !fclose(f));
}
static void check_spine_publishers(void)
{
    static const struct { const char *code, *name; } known[] = {
        {"01", "Nintendo"}, {"08", "Capcom"}, {"41", "Ubisoft"}, {"4Q", "Disney"},
        {"52", "Activision"}, {"5G", "Majesco"}, {"69", "EA"}, {"78", "THQ"},
        {"8P", "SEGA"}, {"A4", "Konami"}, {"AF", "Namco"}, {"B2", "Bandai"},
    };
    unsigned char header[192];
    memcpy(header, rom, sizeof(header));
    for (unsigned i = 0; i <= sizeof(known) / sizeof(known[0]); i++) {
        bool unknown = i == sizeof(known) / sizeof(known[0]);
        memcpy(header + 0xb0, unknown ? "ZZ" : known[i].code, 2);
        unsigned sum = 0x19;
        for (int b = 0xa0; b <= 0xbc; b++) sum += header[b];
        header[0xbd] = (unsigned char)-sum;
        put_file("publisher.gba", header, sizeof(header));
        zipFile z = zipOpen("publisher.zip", APPEND_STATUS_CREATE);
        assert(z);
        zip_file(z, "publisher.gba", header, sizeof(header));
        assert(zipClose(z, NULL) == ZIP_OK);
        unsigned expected = unknown ? 0 : i + 1;
        assert(gba_spine_publisher_id("publisher.gba") == expected);
        assert(gba_spine_publisher_id("publisher.zip") == expected);
        if (!unknown) assert(!strcmp(gba_spine_publisher_name(expected), known[i].name));
    }
    put_file("short-publisher.gba", header, sizeof(header) - 1);
    assert(!gba_spine_publisher_id("short-publisher.gba"));
    assert(!gba_spine_publisher_id("missing-publisher.gba"));
    assert(!gba_spine_publisher_name(0) && !gba_spine_publisher_name(13) && !gba_spine_publisher_name(255));
}

/* Issue #9: listed by mGBA's GBAIsROM rule exactly (0xEA at byte 3
 * AND 0x96 at 0xB2 or an all-zero logo, never a BIOS); launch refuses nothing trunk runs. */
static void mgba_rule(void)
{
    static unsigned char big[64*1024];
    unsigned char h[192];const char *out=NULL;
    /* a hack: renamed title, complement not fixed, the ROM's own branch to 0xC0 and the fixed byte */
    memcpy(big,rom,192);big[0]=0x2e;big[3]=0xea;big[0xb2]=0x96;big[0xa0]^=0x55;
    big[0xc0]=0xfe;big[0xc1]=0xff;big[0xc2]=0xff;big[0xc3]=0xea;   /* a valid program: b . */
    put_file("hack.gba",big,sizeof(big));
    assert(gba_cart_header("hack.gba",h) && gba_cart_loose_header(h));
    assert(gba_cart_prepare("hack.gba",&out)==GBA_CART_OK && !strcmp(out,"hack.gba"));
    /* an unfixed ROM: no logo, no fixed byte, a branch at 3: mGBA plays it */
    memset(big+4,0,156);big[0xb2]=0;
    put_file("unfixed.gba",big,sizeof(big));
    assert(gba_cart_header("unfixed.gba",h) && gba_cart_prepare("unfixed.gba",&out)==GBA_CART_OK);
    /* the fixed byte alone, or the branch with a logo and no fixed byte: not ROMs */
    unsigned char g[2912]={0};g[0xb2]=0x96;
    put_file("fixed-byte-only.gba",g,192);put_file("ereader-sized.gba",g,sizeof(g));
    assert(!gba_cart_header("fixed-byte-only.gba",h) && !gba_cart_header("ereader-sized.gba",h));
    assert(gba_cart_prepare("ereader-sized.gba",&out)==GBA_CART_INVALID);
    memcpy(big,rom,192);big[3]=0xea;big[0xbd]^=1;
    put_file("logo-no-fixed-byte.gba",big,sizeof(big));
    assert(!gba_cart_header("logo-no-fixed-byte.gba",h));
    /* a BIOS image: seven exception vectors that are all branches */
    memset(big,0,sizeof(big));
    for(unsigned i=0;i<7;i++){big[4*i]=0x10+i;big[4*i+3]=0xea;}
    big[0xb2]=0x96;
    put_file("bios.gba",big,16384);
    assert(!gba_cart_header("bios.gba",h));
    /* Launch refuses nothing trunk runs: a header with nothing after it, a 1 MiB cartridge that
     * enters through the ROM mirror (its entry branch points past the file's end), a cartridge whose start-up loads an
     * EWRAM address, an EWRAM jump, a self-branching header: all start, as on trunk. */
    memset(g,0,sizeof(g));g[0]=0x2e;g[3]=0xea;g[0xb2]=0x96;
    put_file("header-only.gba",g,192);
    assert(gba_cart_header("header-only.gba",h) && gba_cart_prepare("header-only.gba",&out)==GBA_CART_OK);
    memset(big,0,sizeof(big));memcpy(big,rom,192);
    big[0]=0xfe;big[1]=0xff;big[2]=0x0f;big[3]=0xea;                 /* b 0x400000: past the end, into the mirror */
    put_file("mirror-entry.gba",big,sizeof(big));
    assert(gba_cart_prepare("mirror-entry.gba",&out)==GBA_CART_OK);
    memset(big,0,sizeof(big));memcpy(big,rom,192);big[0]=0x2e;big[3]=0xea;big[0xb2]=0x96;
    unsigned s=0;for(unsigned i=0xa0;i<=0xbc;i++)s+=big[i];big[0xbd]=(unsigned char)(-((int)s)-0x19);
    big[0xc0]=0x06;big[0xc3]=0xea;                                   /* b +24, as a cartridge crt0 has */
    big[0xc4]=0x10;big[0xc5]=0x00;big[0xc6]=0x9f;big[0xc7]=0xe5;     /* ldr r0, [pc, #16] */
    big[0xdc]=0x00;big[0xdd]=0x00;big[0xde]=0x00;big[0xdf]=0x02;     /* .word 0x02000000 (pc = 0xc4 + 8) */
    put_file("ewram-cart.gba",big,32768);
    assert(gba_cart_header("ewram-cart.gba",h) && gba_cart_prepare("ewram-cart.gba",&out)==GBA_CART_OK);
    big[0xc0]=0;big[0xc3]=0;big[0xc4]=0x18;big[0xc5]=0xf0;big[0xc6]=0x9f;big[0xc7]=0xe5;   /* ldr pc, [pc, #24] */
    big[0xe4]=0xe0;big[0xe5]=0x10;big[0xe6]=0x00;big[0xe7]=0x02;     /* 0x020010e0 */
    put_file("ewram-10e0.gba",big,32768);
    assert(gba_cart_prepare("ewram-10e0.gba",&out)==GBA_CART_OK);
    puts("GBA header: mGBA's ROM rule exactly (hacks, unfixed ROMs; no marker-only data, BIOS); launch refuses nothing trunk runs: PASS");
}
int main(void)
{
    mkdir("sdmc:",0777);
    init_rom();
    check_spine_publishers();
    FILE *f=fopen("direct.GBA","wb");assert(f);fwrite(rom,1,sizeof(rom),f);fclose(f);
    unsigned char h[192];const char *out=NULL;
    assert(gba_cart_is_path("a.GbA")&&gba_cart_is_path("a.ZIP")&&!gba_cart_is_path("a.7z"));
    assert(gba_cart_header("direct.GBA",h));
    assert(gba_cart_prepare("direct.GBA",&out)==GBA_CART_OK&&!strcmp(out,"direct.GBA"));
    rom[0xbd]^=1;f=fopen("bad.gba","wb");fwrite(rom,1,sizeof(rom),f);fclose(f);rom[0xbd]^=1;
    assert(!gba_cart_header("bad.gba",h));
    mgba_rule();
    collide_extracted_identity=true;
    write_zip("one.zip",1,0);
    assert(gba_cart_header("one.zip",h));
    assert(gba_cart_prepare("one.zip",&out)==GBA_CART_OK&&strstr(out,GBA_CART_CACHE_DIR "/"));
    assert(gba_cart_header(out,h));
    char first[200];snprintf(first,sizeof(first),"%s",out);
    struct stat before,after;assert(!stat(out,&before));
    /* A cache hit does not invoke extraction (a rejecting callback proves it). */
    assert(gba_cart_prepare_progress("one.zip",&out,cancelled)==GBA_CART_OK);
    assert(!strcmp(first,out) && progress_calls==0);
    gba_cart_id raw_id, expected;
    bool identity_hit;
    assert(gba_cart_prepare_verified("one.zip",&out,&expected,&identity_hit,NULL)==GBA_CART_OK && !identity_hit);
    assert(gba_cart_identify(out,&raw_id) && !memcmp(raw_id.digest,expected.digest,sizeof(raw_id.digest)));
    /* A prepared ZIP must select the same cartridge policy as the raw ROM. */
    assert(raw_id.crc==expected.crc);
    gba_cart_remember("one.zip",&expected);
    gba_cart_remember(out,&raw_id);
    assert(gba_cart_prepare_verified("one.zip",&out,&expected,&identity_hit,cancelled)==GBA_CART_OK && identity_hit);
    assert(!progress_calls && raw_id.crc==expected.crc &&
           !memcmp(raw_id.digest,expected.digest,sizeof(raw_id.digest)));
    /* Truncated cached output is discarded and extracted again. */
    assert(!truncate(first,128));assert(gba_cart_prepare("one.zip",&out)==GBA_CART_OK);
    assert(!stat(out,&after) && after.st_size==sizeof(rom));
    /* Distinct paths must not alias; source metadata and CRC invalidate too. */
    write_zip("other.zip",1,0);assert(gba_cart_prepare("other.zip",&out)==GBA_CART_OK);assert(strcmp(first,out));
    struct utimbuf newer={before.st_atime,before.st_mtime+10};assert(!utime("one.zip",&newer));
    assert(gba_cart_prepare("one.zip",&out)==GBA_CART_OK && strcmp(first,out));
    char changed[200];snprintf(changed,sizeof(changed),"%s",out);
    rom[300]^=1;write_zip("one.zip",1,0);rom[300]^=1;assert(!utime("one.zip",&newer));
    assert(gba_cart_prepare("one.zip",&out)==GBA_CART_OK && strcmp(changed,out));
    /* Launching a different ZIP removes the old extracted ROM, but a repeat
     * launch of the same ZIP reuses it without an extraction callback. */
    char retained[200];snprintf(retained,sizeof(retained),"%s",out);
    write_zip("evict.zip",1,0);assert(gba_cart_prepare("evict.zip",&out)==GBA_CART_OK);
    assert(access(retained,F_OK));
    collide_extracted_identity=false;
    assert(gba_cart_prepare_progress("evict.zip",&out,cancelled)==GBA_CART_OK);
    DIR *cache_dir=opendir(GBA_CART_CACHE_DIR);assert(cache_dir);unsigned extracted=0;struct dirent *ce;
    while((ce=readdir(cache_dir)))if(strlen(ce->d_name)==20 && !strcmp(ce->d_name+16,".gba"))extracted++;
    closedir(cache_dir);assert(extracted==1);

    zipFile sidecar=zipOpen("mac.zip",APPEND_STATUS_CREATE);assert(sidecar);
    zip_file(sidecar,"__MACOSX/._Game.gba",rom,sizeof(rom));
    zip_file(sidecar,"._Game.gba",rom,sizeof(rom));
    zip_file(sidecar,"Game.gba",rom,sizeof(rom));
    assert(zipClose(sidecar,NULL)==ZIP_OK);
    assert(gba_cart_header("mac.zip",h));
    assert(gba_cart_prepare("mac.zip",&out)==GBA_CART_OK);
    write_zip("many.zip",2,0);
    assert(!gba_cart_header("many.zip",h));
    assert(gba_cart_prepare("many.zip",&out)==GBA_CART_MULTI_ROM);
    write_zip("crc.zip",1,1);
    assert(gba_cart_prepare_verified("crc.zip",&out,&expected,&identity_hit,NULL)==GBA_CART_CORRUPT);
    assert(!out && !expected.size && !identity_hit);
    f=fopen("broken.zip","wb");assert(f);fwrite("not a zip",1,9,f);fclose(f);
    assert(gba_cart_prepare("broken.zip",&out)==GBA_CART_CORRUPT);
    /* Oversized dumps of bank-switched cartridges require their mapper. */
    unsigned code=rom[0xac];
    rom[0xac]='M';rom[0xbd]+=code-'M';
    write_large_zip("banks.zip",GBA_CART_MAX_BYTES,1131,false);
    const char *video="Game Boy Advance Video - Shark Tale (USA) (Rev 6).gba";
    f=fopen(video,"wb");assert(f);
    assert(fwrite(rom,1,sizeof(rom),f)==sizeof(rom) && !fclose(f));
    assert(!truncate(video,64u*1024*1024));
    assert(gba_cart_too_large("banks.zip") && gba_cart_too_large(video));
    assert(gba_cart_prepare("banks.zip",&out)==GBA_CART_TOO_LARGE);
    assert(gba_cart_prepare(video,&out)==GBA_CART_TOO_LARGE);
    read_bytes=0;
    assert(!gba_cart_identify(video,&raw_id));
    assert(read_bytes>=192 && read_bytes<=256*1024);
    assert(!gba_cart_too_large("one.zip") && !gba_cart_too_large("missing.gba"));
    {const char *e=gba_cart_error(GBA_CART_TOO_LARGE),*nl=strchr(e,'\n');
     assert(nl && !strncmp(e,"Could not start the game",(size_t)(nl-e)) && strstr(nl,"switches between banks"));}
    rom[0xac]=code;rom[0xbd]-=code-'M';
    write_large_zip("tail.zip",GBA_CART_MAX_BYTES,1131,true);
    assert(gba_cart_header("tail.zip",h));
    bulk_crc_bytes=0;
    assert(gba_cart_prepare_verified("tail.zip",&out,&expected,&identity_hit,NULL)==GBA_CART_OK && !identity_hit);
    assert(bulk_crc_bytes==GBA_CART_MAX_BYTES);
    struct stat clipped;
    assert(!stat(out,&clipped) && clipped.st_size==GBA_CART_MAX_BYTES);
    gba_cart_id zip_id,clipped_id;
    assert(gba_cart_identify("tail.zip",&zip_id) && gba_cart_identify(out,&clipped_id));
    assert(!memcmp(&expected,&clipped_id,sizeof(expected)));
    check_warm_extraction("tail.zip",out,&clipped_id,192);
    f=fopen("tail.gba","wb");assert(f);
    assert(fwrite(rom,1,sizeof(rom),f)==sizeof(rom));
    assert(!fseek(f,GBA_CART_MAX_BYTES+1130,SEEK_SET) && fputc(3,f)==3 && !fclose(f));
    assert(gba_cart_prepare("tail.gba",&out)==GBA_CART_OK && !strcmp(out,"tail.gba"));
    assert(gba_cart_identify(out,&raw_id));
    assert(!memcmp(&raw_id,&zip_id,sizeof(raw_id)) && !memcmp(&raw_id,&clipped_id,sizeof(raw_id)));
    gba_cart_remember(out,&raw_id);
    assert(gba_cart_cached_for_launch(out,&clipped_id) && !memcmp(&raw_id,&clipped_id,sizeof(raw_id)));
    /* Corruption outside the mapped window still invalidates a ZIP. */
    f=fopen("tail.zip","r+b");assert(f);
    assert(!fseek(f,30+strlen("big.gba")+GBA_CART_MAX_BYTES,SEEK_SET) && fputc(9,f)==9 && !fclose(f));
    assert(!gba_cart_identify("tail.zip",&zip_id));
    assert(gba_cart_prepare("tail.zip",&out)==GBA_CART_CORRUPT);
    check_rom_window_limits(&raw_id);
    write_large_zip("stored.zip",GBA_CART_MAX_BYTES,0,true);
    archive_seeks=archive_buffers=archive_bulk_reads=0;
    assert(gba_cart_prepare("stored.zip",&out)==GBA_CART_OK);
    /* A full stored member is streamed despite minizip's seek before every block. */
    printf("32 MiB ZIP extraction: %u backing seeks, %u read buffers\n",archive_seeks,archive_buffers);
    assert(archive_buffers==1 && archive_seeks<128 && archive_bulk_reads>0);
    assert(gba_cart_identify(out,&clipped_id));
    check_warm_extraction("stored.zip",out,&clipped_id,0);
    check_archive_read_error();
    write_large_zip("max.zip",GBA_CART_MAX_BYTES,0,false);
    assert(gba_cart_header("max.zip",h));
    assert(gba_cart_prepare_progress("max.zip",&out,cancelled)!=GBA_CART_OK);
    assert(progress_calls>=2);
    /* A refused buffer only makes the copy slower. */
    clear_cache();largest_buffer=0;reserved=0;refuse_buffer=true;buffer_seen=false;
    refuse_archive_buffer=true;archive_buffers=archive_bulk_reads=0;
    assert(gba_cart_prepare("max.zip",&out)==GBA_CART_OK && !largest_buffer && reserved==GBA_CART_MAX_BYTES);
    assert(archive_buffers==1 && !archive_bulk_reads);
    refuse_buffer=refuse_archive_buffer=false;
    /* A short write or a failed close: an error, no cache file left, and the next start succeeds. */
    for(int fault=0;fault<2;fault++) {
        clear_cache();largest_buffer=0;buffered=NULL;buffer_seen=false;
        short_write=!fault;fail_close=fault;
        assert(gba_cart_prepare("max.zip",&out)!=GBA_CART_OK && !cache_files());
        assert(!short_write && !fail_close);
    }
    clear_cache();largest_buffer=0;reserved=0;member_bytes=0;buffer_seen=false;
    bytes_before_archive_buffer=bytes_before_write_buffer=0;
    bool verified_hit;
    bulk_crc_bytes=0;
    assert(gba_cart_prepare_verified("max.zip",&out,&clipped_id,&verified_hit,NULL)==GBA_CART_OK && !verified_hit);
    struct stat st;assert(!stat(out,&st) && st.st_size==GBA_CART_MAX_BYTES);
    assert(largest_buffer>=EXTRACT && reserved==GBA_CART_MAX_BYTES);
    assert(bytes_before_archive_buffer>0 && bytes_before_write_buffer>0);
    assert(!bulk_crc_bytes);
    assert(gba_cart_identify(out,&raw_id) && !memcmp(&raw_id,&clipped_id,sizeof(raw_id)));
    check_warm_extraction("max.zip",out,&clipped_id,0);
    unsigned char fp[192];uint32_t raw_crc,zip_crc;
    assert(gba_cart_index_fingerprint("max.zip",fp,&zip_crc));
    assert(gba_cart_fingerprint(out,fp,&raw_crc));
    assert(gba_cart_index_fingerprint(out,fp,&raw_crc));assert(raw_crc==zip_crc);
    read_bytes=0;
    assert(gba_cart_fingerprint(out,fp,&raw_crc));assert(raw_crc==zip_crc);
    assert(read_bytes<=192+5*4096+40); /* Independent of the 32 MiB size. */
    /* Same size and mtime, changed body sample: fail closed, worker rehashes. */
    struct stat original;assert(!stat(out,&original));
    FILE *mut=fopen(out,"r+b");assert(mut);assert(!fseek(mut,original.st_size-1,SEEK_SET));fputc(1,mut);fclose(mut);
    struct utimbuf stamp={original.st_atime,original.st_mtime};assert(!utime(out,&stamp));
    assert(gba_cart_fingerprint(out,fp,&raw_crc));
    assert(gba_cart_index_fingerprint(out,fp,&raw_crc));assert(raw_crc!=zip_crc);
    /* A same-size, valid-looking extracted ROM does not replace the ZIP member. */
    assert(gba_cart_prepare("max.zip",&out)==GBA_CART_OK);
    assert(gba_cart_fingerprint(out,fp,&raw_crc) && raw_crc==zip_crc);
    mut=fopen(out,"r+b");assert(mut && !fseek(mut,4096,SEEK_SET));fputc(1,mut);fclose(mut);
    /* Bad cache entries never yield a save owner; the worker repairs them. */
    DIR *ids=opendir(BBP_CACHE_DIR "/gba-id");assert(ids);struct dirent *entry;
    while((entry=readdir(ids)))if(strstr(entry->d_name,".sha256")) {
        char file[512];snprintf(file,sizeof(file),BBP_CACHE_DIR "/gba-id/%s",entry->d_name);
        FILE *bad=fopen(file,"wb");assert(bad);fputs("torn",bad);fclose(bad);
    }
    closedir(ids);assert(gba_cart_fingerprint(out,fp,&raw_crc));
    assert(gba_cart_index_fingerprint(out,fp,&raw_crc));assert(raw_crc!=zip_crc);
    mkdir("twin-a",0700);mkdir("twin-b",0700);
    f=fopen("twin-a/Same.gba","wb");assert(f);assert(fwrite(rom,1,sizeof(rom),f)==sizeof(rom));fclose(f);
    assert(gba_cart_fingerprint("twin-a/Same.gba",fp,&raw_crc));
    assert(gba_cart_index_fingerprint("twin-a/Same.gba",fp,&raw_crc));
    rom[300]^=1; /* Identical header, different body: distinct save owner. */
    f=fopen("twin-b/Same.gba","wb");assert(f);assert(fwrite(rom,1,sizeof(rom),f)==sizeof(rom));fclose(f);
    assert(gba_cart_fingerprint("twin-b/Same.gba",fp,&zip_crc));
    assert(gba_cart_index_fingerprint("twin-b/Same.gba",fp,&zip_crc));assert(raw_crc!=zip_crc);
    assert(!rename("twin-a/Same.gba","Moved.gba"));
    assert(gba_cart_fingerprint("Moved.gba",fp,&zip_crc));assert(raw_crc==zip_crc);
    puts("gba_cart: raw/ZIP headers, CRC, multiple members, 32 MiB streaming, cancellation and bounds: PASS");
    return 0;
}
