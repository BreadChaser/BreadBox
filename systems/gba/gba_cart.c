#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "gba_cart.h"
#include "bb_paths.h"
#include "gba_paths.h"
#include "bb_after_game.h"
#include "gba_sd_stamp.h"
#include "cold_code.h"
#ifdef __3DS__
#include <3ds.h>
#include "gba_cart_vfs.h"
#include "gba_saveid.h"
#include "safefile.h"
#define open_read_zip safe_zip_open
#define CART_READ_CANCELED() safe_read_cancelled(NULL)
#else
#define open_read_zip unzOpen64
#define CART_READ_CANCELED() false
#endif

#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <errno.h>
#include <limits.h>
#include <stdlib.h>
#include <stdint.h>
#include <dirent.h>
#include <time.h>
#include <minizip/unzip.h>
#include <unistd.h>
#include <zlib.h>
#ifdef __linux__
#include <linux/magic.h>
#include <sys/vfs.h>
#endif

static const unsigned char nintendo_logo[156] = {
  0x24,0xff,0xae,0x51,0x69,0x9a,0xa2,0x21,0x3d,0x84,0x82,0x0a,0x84,0xe4,0x09,0xad,
  0x11,0x24,0x8b,0x98,0xc0,0x81,0x7f,0x21,0xa3,0x52,0xbe,0x19,0x93,0x09,0xce,0x20,
  0x10,0x46,0x4a,0x4a,0xf8,0x27,0x31,0xec,0x58,0xc7,0xe8,0x33,0x82,0xe3,0xce,0xbf,
  0x85,0xf4,0xdf,0x94,0xce,0x4b,0x09,0xc1,0x94,0x56,0x8a,0xc0,0x13,0x72,0xa7,0xfc,
  0x9f,0x84,0x4d,0x73,0xa3,0xca,0x9a,0x61,0x58,0x97,0xa3,0x27,0xfc,0x03,0x98,0x76,
  0x23,0x1d,0xc7,0x61,0x03,0x04,0xae,0x56,0xbf,0x38,0x84,0x00,0x40,0xa7,0x0e,0xfd,
  0xff,0x52,0xfe,0x03,0x6f,0x95,0x30,0xf1,0x97,0xfb,0xc0,0x85,0x60,0xd6,0x80,0x25,
  0xa9,0x63,0xbe,0x03,0x01,0x4e,0x38,0xe2,0xf9,0xa2,0x34,0xff,0xbb,0x3e,0x03,0x44,
  0x78,0x00,0x90,0xcb,0x88,0x11,0x3a,0x94,0x65,0xc0,0x7c,0x63,0x87,0xf0,0x3c,0xaf,
  0xd6,0x25,0xe4,0x8b,0x38,0x0a,0xac,0x72,0x21,0xd4,0xf8,0x07
};

static int suffix_eq(const char *s, const char *ext)
{
    size_t a, b;
    if (!s) return 0;
    a = strlen(s); b = strlen(ext);
    if (a < b) return 0;
    s += a - b;
    while (*s && *ext) if (tolower((unsigned char)*s++) != *ext++) return 0;
    return !*ext;
}

bool gba_cart_is_path(const char *path)
{ return suffix_eq(path, ".gba") || suffix_eq(path, ".zip"); }

/* The Nintendo check: the logo and the header complement byte, as the BIOS reads them. */
static int nintendo_header(const unsigned char h[192])
{
    unsigned sum = 0;
    if (memcmp(h + 4, nintendo_logo, sizeof(nintendo_logo))) return 0;
    for (unsigned i = 0xa0; i <= 0xbc; ++i) sum += h[i];
    return (unsigned char)(-(int)sum - 0x19) == h[0xbd];
}

/* mGBA's GBAIsROM and GBAIsBIOS, the correctness bar (issue #9): the ARM branch every ROM starts with (0xEA at
 * byte 3) AND either the fixed 0x96 at 0xB2 or an all-zero logo region (an unfixed ROM); never a BIOS image (seven
 * exception vectors that are all branches). Many ROM hacks rename the internal title without fixing the complement
 * byte; the core starts games directly (boot mode "game"), so no BIOS ever reads the logo or the complement. */
static int mgba_rom(const unsigned char h[192])
{
    if (h[3] != 0xea) return 0;
    if (h[0xb2] != 0x96)
        for (unsigned i = 4; i < 4 + 0x9c; ++i) if (h[i]) return 0;
    unsigned vectors = 0;
    for (unsigned i = 0; i < 7; ++i) vectors += h[4 * i + 3] == 0xea && !h[4 * i + 2];
    return vectors < 7;
}

/* A listable GBA header: the Nintendo check as before (no game listed today changes) or mGBA's rule. */
static int valid_header(const unsigned char h[192])
{
    return nintendo_header(h) || mgba_rom(h);
}

/* THE LOOSE-HEADER FILE (issue #9), the one predicate every save-adoption path consults
 * (tools/architecture/loose-header-guard.py lists and enforces them): a file listed only by mGBA's rule, not by the
 * Nintendo check (a ROM hack that renamed its title without fixing the complement, or has no logo). It ADOPTS no old
 * save (no replacement inheritance, no 0.9.4 or file-name save, no Continue or postcard), is ASKED nothing, MARKS
 * nothing on files it does not own, and is never a peer or claimant of anyone's old files (before any peer budget).
 * Favorites and play time follow trunk's rules (cosmetic; ownership-round3/SIMPLIFY-review.md). */
bool gba_cart_loose_header(const unsigned char header[192]) { return !nintendo_header(header) && mgba_rom(header); }

static int member_is_gba(const char *name)
{
    const char *base=strrchr(name,'/');base=base?base+1:name;
    return strncmp(name,"__MACOSX/",9) && strncmp(base,"._",2) && suffix_eq(name,".gba");
}

static gba_cart_result zip_find(unzFile z, int *is_gba, unz_file_info64 *chosen, unz64_file_pos *pos)
{
    unz_global_info64 gi;
    char name[1024];
    unsigned count = 0;
    if (unzGetGlobalInfo64(z, &gi) != UNZ_OK || !gi.number_entry || gi.number_entry > 1024 || unzGoToFirstFile(z) != UNZ_OK)
        return GBA_CART_CORRUPT;
    *is_gba = 0;
    for (ZPOS64_T i = 0; i < gi.number_entry; ++i) {
        unz_file_info64 fi;
        if (unzGetCurrentFileInfo64(z, &fi, name, sizeof(name), NULL, 0, NULL, 0) != UNZ_OK ||
            fi.size_filename >= sizeof(name)) return GBA_CART_CORRUPT;
        name[fi.size_filename] = 0;
        if (member_is_gba(name)) {
            ++count;
            if (count == 1) {
                if (unzGetFilePos64(z,pos)!=UNZ_OK) return GBA_CART_CORRUPT;
                *chosen=fi;*is_gba=1;
            }
        }
        if (i + 1 < gi.number_entry && unzGoToNextFile(z) != UNZ_OK) return GBA_CART_CORRUPT;
    }
    return count > 1 ? GBA_CART_MULTI_ROM : GBA_CART_OK;
}

/* Keep decompression bounded even when the stored game has trailing data. */
#define ARCHIVE_ROM_LIMIT (512u * 1024u * 1024u)
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
/* Read only. The import overlay drains the member and checks both closes. */
BB_MENU_CODE void *gba_cart_import_zip(const char *path, uint64_t *size)
{
    unzFile zip = unzOpen64(path);
    if (!zip) return NULL;
    unz_file_info64 info;
    unz64_file_pos pos;
    int has;
    if (zip_find(zip, &has, &info, &pos) == GBA_CART_OK && has && !(info.flag & 1) &&
        info.uncompressed_size >= 192 && info.uncompressed_size <= ARCHIVE_ROM_LIMIT &&
        unzGoToFilePos64(zip, &pos) == UNZ_OK && unzOpenCurrentFile(zip) == UNZ_OK) {
        *size = info.uncompressed_size;
        return zip;
    }
    unzClose(zip);
    return NULL;
}
#endif
/* The extracted copy is written through this buffer, its full size reserved first. On the Old 3DS
 * a 32 MiB file written in small stdio pieces takes 140-220 s (one SD allocation per piece, slower
 * as the file grows); with a 256 KiB buffer it takes about 6 s (sd-bench, 2026-11-20). */
#define EXTRACT_BUFFER (256u * 1024u)
#define ZIP_READ_BUFFER (128u * 1024u)

typedef struct {
    zlib_filefunc64_def stdio;
    unsigned char *buffer;
    uLong buffered, consumed;
    ZPOS64_T position;
    bool positioned, short_fill;
} zip_input;

static BB_MENU_CODE voidpf zip_input_open(voidpf opaque, const void *path, int mode)
{
    zip_input *input = opaque;
    FILE *file = input->stdio.zopen64_file(input->stdio.opaque, path, mode);
    if (!file) return NULL;
    input->position = 0;
    input->positioned = true;
    return file;
}

static BB_MENU_CODE uLong zip_input_read_ahead(zip_input *input, voidpf stream, unsigned char *out, uLong size)
{
    uLong count = 0;
    while (count < size) {
        if (input->consumed == input->buffered) {
            if (input->short_fill) break;
            input->buffered = input->stdio.zread_file(input->stdio.opaque, stream, input->buffer, ZIP_READ_BUFFER);
            input->consumed = 0;
            input->short_fill = input->buffered < ZIP_READ_BUFFER;
            if (!input->buffered) break;
        }
        uLong available = input->buffered - input->consumed;
        uLong take = size - count < available ? size - count : available;
        memcpy(out + count, input->buffer + input->consumed, take);
        input->consumed += take;
        count += take;
    }
    return count;
}

static BB_MENU_CODE uLong zip_input_read(voidpf opaque, voidpf stream, void *out, uLong size)
{
    zip_input *input = opaque;
    uLong count = input->buffer ? zip_input_read_ahead(input, stream, out, size) :
                                  input->stdio.zread_file(input->stdio.opaque, stream, out, size);
    input->position += count;
    if (count < size) input->positioned = false;
    return count;
}

static BB_MENU_CODE ZPOS64_T zip_input_tell(voidpf opaque, voidpf stream)
{
    zip_input *input = opaque;
    if (input->positioned) return input->position;
    return input->stdio.ztell64_file(input->stdio.opaque, stream);
}

static BB_MENU_CODE long zip_input_seek(voidpf opaque, voidpf stream, ZPOS64_T offset, int origin)
{
    zip_input *input = opaque;
    /* Minizip seeks to the start of every compressed block. A sequential
     * read is already there, so keep the unread portion of the buffer. */
    if (origin == ZLIB_FILEFUNC_SEEK_CUR && input->consumed != input->buffered) {
        if (offset > (ZPOS64_T)-1 - input->position) return -1;
        offset += input->position;
        origin = ZLIB_FILEFUNC_SEEK_SET;
    }
    bool absolute = origin == ZLIB_FILEFUNC_SEEK_SET;
    if (absolute && input->positioned && offset == input->position)
        return 0;
    long result = input->stdio.zseek64_file(input->stdio.opaque, stream, offset, origin);
    input->consumed = input->buffered = 0;
    input->short_fill = false;
    input->position = offset;
    input->positioned = result == 0 && absolute;
    if (result == 0 && input->buffer && !absolute) {
        input->position = input->stdio.ztell64_file(input->stdio.opaque, stream);
        input->positioned = input->position != (ZPOS64_T)-1;
    }
    return result;
}

static BB_MENU_CODE int zip_input_close(voidpf opaque, voidpf stream)
{
    zip_input *input = opaque;
    int result = input->stdio.zclose_file(input->stdio.opaque, stream);
    free(input->buffer);
    input->buffer = NULL;
    return result;
}

static BB_MENU_CODE unzFile zip_input_begin(const char *path, zip_input *input)
{
    *input = (zip_input){0};
    fill_fopen64_filefunc(&input->stdio);
    zlib_filefunc64_def callbacks = input->stdio;
    callbacks.opaque = input;
    callbacks.zopen64_file = zip_input_open;
    callbacks.zread_file = zip_input_read;
    callbacks.ztell64_file = zip_input_tell;
    callbacks.zseek64_file = zip_input_seek;
    callbacks.zclose_file = zip_input_close;
    return unzOpen2_64(path, &callbacks);
}

static bool zip_header(unzFile zip, unz64_file_pos *pos, unsigned char header[192])
{
    if(unzGoToFilePos64(zip,pos)!=UNZ_OK || unzOpenCurrentFile(zip)!=UNZ_OK)return false;
    bool ok=unzReadCurrentFile(zip,header,192)==192 && valid_header(header);
    return unzCloseCurrentFile(zip)==UNZ_OK && ok;
}

static bool cart_header(const char *path, unsigned char header[192], bool catalog)
{
    if (!path || !header) return false;
    if (suffix_eq(path, ".gba")) {
        FILE *f = fopen(path, "rb");
        int ok = f && fread(header, 1, 192, f) == 192 && valid_header(header);
        if (f) fclose(f);
        return ok;
    }
    if (suffix_eq(path, ".zip")) {
        unzFile z = open_read_zip(path);
        unz_file_info64 fi;
        int has;unz64_file_pos pos;
        if (!z) return false;
        gba_cart_result r = zip_find(z,&has,&fi,&pos);
        bool ok = r == GBA_CART_OK && has && fi.uncompressed_size >= 192 && !(fi.flag & 1);
        if (ok && fi.uncompressed_size > ARCHIVE_ROM_LIMIT) {
            /* Recognizable oversized games can show the launch error in the Collection.
             * A stored member with contradictory size fields cannot be one of them. */
            struct stat st;
            ok = catalog && !stat(path,&st) && st.st_size > 0 &&
                 fi.compressed_size <= (uint64_t)st.st_size &&
                 (fi.compression_method == Z_DEFLATED ||
                  (fi.compression_method == 0 && fi.compressed_size == fi.uncompressed_size));
        }
        if (ok) ok = zip_header(z,&pos,header);
        unzClose(z);
        return ok;
    }
    return false;
}

bool gba_cart_header(const char *path, unsigned char header[192])
{
    return cart_header(path,header,false);
}

bool gba_cart_catalog_header(const char *path, unsigned char header[192])
{
    return cart_header(path,header,true);
}

/* Cache names never contain member names. Metadata binds a verified extraction
 * to the full source identity, including the central-directory CRC. */
static char cached_rom[160];
void gba_cart_forget_extraction(const char *path)
{
    if(!cached_rom[0] || strcmp(path,cached_rom))return;
    char meta[180];
    snprintf(meta,sizeof(meta),"%s.meta",cached_rom);
    remove(meta);
}
static int ensure_cache(void)
{
    char rom_dir[160];
    bbp_path(rom_dir,sizeof(rom_dir),BBP_ROM_CACHE_DIR,BBP_GAME(GBA_SYSTEM_ID,NULL),0,NULL);
    const char *dirs[]={BBP_PARENT_DIR,BBP_ROOT,BBP_CACHE_DIR,rom_dir};
    for(unsigned i=0;i<sizeof(dirs)/sizeof(*dirs);i++)
        if(mkdir(dirs[i],0777) && errno!=EEXIST)return 0;
    remove(BBP_OBSOLETE_ROM_FILE); /* obsolete single-slot cache */
    DIR *d=opendir(rom_dir);struct dirent *e;
    if(d){while((e=readdir(d))) {
        if(strlen(e->d_name)==25 && !strcmp(e->d_name+16,".gba.part") &&
           strspn(e->d_name,"0123456789abcdef")==16) {
            char part[180],stem[26];snprintf(stem,sizeof(stem),"%.25s",e->d_name);bbp_path(part,sizeof(part),BBP_ROM_CACHE,BBP_GAME(GBA_SYSTEM_ID,stem),0,NULL);remove(part);
        }
    }closedir(d);}

    return 1;
}
static bool same_file(const struct stat *, const struct stat *);
/* A full hash can be cancelled: the Continue and Settings workers (folder builds)
 * and a shortcut start's search pass their own callback. */
#define HASH_CANCEL_PARAMS ,bool (*cancel)(void *),void *arg
#define HASH_CANCEL_ARGS ,cancel,arg
#define HASH_NO_CANCEL ,NULL,NULL
#define HASH_CANCELLED (cancel && cancel(arg))
static bool hash_zip(const char *path,gba_cart_id *id HASH_CANCEL_PARAMS);
static bool cart_hash_add(gba_cart_hash *hash, const void *bytes, size_t count, bool checksum);
static bool cart_hash_finish(gba_cart_hash *hash, gba_cart_id *id, const uint32_t *verified_crc);
static bool hash_stored_prefix(unzFile zip, unz64_file_pos *pos, gba_cart_id *id);
static bool zip_cache_matches(const char *zip,const char *raw)
{
    gba_cart_id source, copy;
    return hash_zip(zip,&source HASH_NO_CANCEL) && gba_cart_identify(raw,&copy) &&
        !memcmp(source.digest,copy.digest,sizeof(source.digest));
}

static void cache_identity(const char *path,const struct stat *st,const unz_file_info64 *fi,
                           char *identity,size_t cap)
{
    snprintf(identity,cap,"BBGBAZIP2 %llu %lld %08lx %llu %llu %lld %ld\n%s",
        (unsigned long long)st->st_size,(long long)st->st_mtime,(unsigned long)fi->crc,
        (unsigned long long)fi->uncompressed_size,(unsigned long long)st->st_ino,
        (long long)st->st_ctime,
#ifdef __linux__
        st->st_ctim.tv_nsec,
#else
        0L,
#endif
        path);
    uint64_t hash=UINT64_C(14695981039346656037);
    for(const unsigned char *p=(const unsigned char *)identity;*p;p++)hash=(hash^*p)*UINT64_C(1099511628211);
    char stem[17];snprintf(stem,sizeof(stem),"%016llx",(unsigned long long)hash);
    bbp_path(cached_rom,sizeof(cached_rom),BBP_ROM_CACHE,BBP_GAME(GBA_SYSTEM_ID,stem),0,".gba");
}
static int cache_hit(const char *identity,unsigned long long bytes)
{
    char meta[180],actual[1400];struct stat st;unsigned char h[192];
    snprintf(meta,sizeof(meta),"%s.meta",cached_rom);
    FILE *f=fopen(meta,"rb");if(!f)return 0;
    size_t n=fread(actual,1,sizeof(actual)-1,f);actual[n]=0;int ok=!ferror(f)&&feof(f)&&!strcmp(actual,identity);fclose(f);
    if(!ok || stat(cached_rom,&st) || (unsigned long long)st.st_size!=bytes || !gba_cart_header(cached_rom,h))return 0;
    return 1;
}

static bool cached(const char *path, gba_cart_id *id, bool strict, uint64_t *extract_stamp);
static bool disk_sample(const char *path, uint64_t size, uint64_t stamp,
                        uint32_t *sample, uint32_t *dense);

static bool check_cached_zip(const char *path, unzFile zip, unz64_file_pos *pos,
                              const unz_file_info64 *member, const struct stat *original,
                              gba_cart_id *expected)
{
    gba_cart_id source, copy;
    uint64_t extract_stamp = 0;
    if (expected) {
        if (!cached(path,&source,true,&extract_stamp)) return false;
    } else if (member->compression_method == 0 && member->uncompressed_size > GBA_CART_MAX_BYTES) {
        /* The cold extraction already checked the complete ZIP CRC. The
         * usable stored data ends at 32 MiB, even with a huge padded tail. */
        struct stat after;
        if (!hash_stored_prefix(zip,pos,&source) ||
            gba_cart_needs_banks(member->uncompressed_size,source.header) ||
            stat(path,&after) || !same_file(original,&after))
            return false;
    } else {
        return zip_cache_matches(path,cached_rom);
    }
    /* Preserve the ordinary warm-launch identity checks. The app-managed
     * extract has the same metadata, size, header and sampled identity. */
    if (extract_stamp) {
        uint32_t sample;
        if (!disk_sample(cached_rom,source.size,extract_stamp,&sample,NULL) || sample!=source.sample) return false;
    } else if (!(expected ? gba_cart_cached(cached_rom,&copy) : gba_cart_identify(cached_rom,&copy)) ||
               memcmp(source.digest,copy.digest,sizeof(source.digest))) {
        return false;
    }
    if (expected) *expected=source;
    return true;
}
/* Only one extracted cartridge survives a launch. Metadata never owns saves. */
static int cache_room(unsigned long long incoming)
{
    (void)incoming;
    char rom_dir[160];
    bbp_path(rom_dir,sizeof(rom_dir),BBP_ROM_CACHE_DIR,BBP_GAME(GBA_SYSTEM_ID,NULL),0,NULL);
    DIR *d=opendir(rom_dir);if(!d)return 0;
    struct dirent *e;int ok=1;
    while((e=readdir(d))) {
        size_t n=strlen(e->d_name);
        if(n!=20 || strcmp(e->d_name+16,".gba") || strspn(e->d_name,"0123456789abcdef")!=16)continue;
        char file[180],meta[190],stem[21];snprintf(stem,sizeof(stem),"%.20s",e->d_name);bbp_path(file,sizeof(file),BBP_ROM_CACHE,BBP_GAME(GBA_SYSTEM_ID,stem),0,NULL);
        if(!strcmp(file,cached_rom))continue;
        snprintf(meta,sizeof(meta),"%s.meta",file);
        if(remove(file))ok=0;
        if(remove(meta) && errno!=ENOENT)ok=0;
    }
    closedir(d);return ok;
}

static gba_cart_result prepare(const char *path, const char **rom_path, gba_cart_id *expected,
                               bool *verified_hit, bool (*progress)(unsigned, unsigned))
{
    if (!path || !rom_path) return GBA_CART_INVALID;
    *rom_path = NULL;
    if (suffix_eq(path, ".7z")) return GBA_CART_UNSUPPORTED;
    if (suffix_eq(path, ".gba")) {
        /* A sampled hit can skip header preparation, never the full
         * cartridge check in gba_cart_launch_identify. */
        if (expected && gba_cart_cached_for_launch(path,expected)) {
            *verified_hit=true;
            *rom_path=path;
            return GBA_CART_OK;
        }
        struct stat st; unsigned char h[192];
        if (stat(path,&st) || st.st_size < 192) return GBA_CART_IO_ERROR;
        if (!gba_cart_header(path,h)) return GBA_CART_INVALID;
        if (gba_cart_needs_banks(st.st_size,h)) return GBA_CART_TOO_LARGE;
        *rom_path=path; return GBA_CART_OK;
    }
    if (!suffix_eq(path, ".zip")) return GBA_CART_INVALID;
    zip_input input;
    unzFile z=zip_input_begin(path,&input); unz_file_info64 fi; unz64_file_pos pos;int has=0;
    if (!z) return GBA_CART_CORRUPT;
    gba_cart_result r=zip_find(z,&has,&fi,&pos);
    if (r!=GBA_CART_OK) {unzClose(z);return r;}
    if (!has) {unzClose(z);return GBA_CART_INVALID;}
    if (fi.flag & 1) {unzClose(z);return GBA_CART_UNSUPPORTED;}
    if (fi.uncompressed_size<192) {unzClose(z);return GBA_CART_INVALID;}
    if (fi.uncompressed_size>ARCHIVE_ROM_LIMIT) {unzClose(z);return GBA_CART_ARCHIVE_TOO_LARGE;}
    if (fi.uncompressed_size>GBA_CART_MAX_BYTES) {
        unsigned char header[192];
        if (!zip_header(z,&pos,header)) {unzClose(z);return GBA_CART_INVALID;}
        if (gba_cart_needs_banks(fi.uncompressed_size,header)) {unzClose(z);return GBA_CART_TOO_LARGE;}
    }
    uint32_t mapped=gba_cart_mapped_bytes(fi.uncompressed_size);
    if (!ensure_cache()) {unzClose(z);return GBA_CART_IO_ERROR;}
    struct stat source;char identity[1400],part[180],meta[180];
    if(strlen(path)>1024 || stat(path,&source)){unzClose(z);return GBA_CART_IO_ERROR;}
    cache_identity(path,&source,&fi,identity,sizeof(identity));
    if(cache_hit(identity,mapped) &&
       check_cached_zip(path,z,&pos,&fi,&source,expected)) {
        bool ok=cache_room(0);
        unzClose(z);
        if(!ok)return GBA_CART_IO_ERROR;
        *rom_path=cached_rom;
        if(verified_hit)*verified_hit=true;
        return GBA_CART_OK;
    }
    snprintf(meta,sizeof(meta),"%s.meta",cached_rom);remove(meta);remove(cached_rom);
    if(!cache_room(mapped)){unzClose(z);return GBA_CART_IO_ERROR;}
    snprintf(part,sizeof(part),"%s.part",cached_rom);remove(part);
    FILE *out=fopen(part,"wb");
    if (!out) {unzClose(z);return GBA_CART_IO_ERROR;}
    gba_cart_hash *hash=expected?gba_cart_hash_start(mapped):NULL;
    const bool whole_member = mapped == fi.uncompressed_size;
    bool opened=unzGoToFilePos64(z,&pos)==UNZ_OK && unzOpenCurrentFile(z)==UNZ_OK;
    bool ok=opened && (!expected || hash);
    unsigned char scratch[32768]; unsigned long long total=0;
    /* The first read establishes the inflater window. Allocate both optional buffers
     * after the hash and inflater, leaving the write buffer first choice of spare RAM. */
    int n=ok?unzReadCurrentFile(z,scratch,sizeof(scratch)):-1;
    char *write_buffer=ok && n>0?malloc(EXTRACT_BUFFER):NULL;   /* without it the copy is only slower */
    if(write_buffer && setvbuf(out,write_buffer,_IOFBF,EXTRACT_BUFFER)){free(write_buffer);write_buffer=NULL;}
    if (n > 0) input.buffer = malloc(ZIP_READ_BUFFER);
    if(ok && n>0 && ftruncate(fileno(out),(off_t)mapped)){}   /* one reservation, not one per write; best effort */
    if (progress && !progress(0, (unsigned)fi.uncompressed_size)) ok=0;
    while(ok) {
        if(n<0) {ok=0;break;}
        if(n==0) break;
        if(total+(unsigned)n>fi.uncompressed_size) {ok=0;break;}
        size_t keep=total<mapped?mapped-total:0;
        if(keep>(size_t)n)keep=(size_t)n;
        if(keep && (fwrite(scratch,1,keep,out)!=keep ||
           (hash && !cart_hash_add(hash,scratch,keep,!whole_member)))) {ok=0;break;}
        total+=(unsigned)n;
        if (progress && (total % (256*1024) == 0 || total == fi.uncompressed_size) && !progress((unsigned)total, (unsigned)fi.uncompressed_size)) {ok=0;break;}
        n=unzReadCurrentFile(z,scratch,sizeof(scratch));
    }
    if(opened && unzCloseCurrentFile(z)!=UNZ_OK) ok=0; /* minizip reports CRC failures here */
    if(total!=fi.uncompressed_size) ok=0;
    /* For an entire member, minizip just verified the CRC of these exact bytes.
     * A mapped prefix needs its own CRC. The extracted file still gets a full
     * digest readback before launch. */
    const uint32_t crc = (uint32_t)fi.crc;
    if(expected && !cart_hash_finish(hash,ok?expected:NULL,whole_member?&crc:NULL))ok=false;
    if(fclose(out)) ok=0;
    free(write_buffer);
    unzClose(z);
    struct stat after;
    if(stat(path,&after) || !same_file(&source,&after))ok=0;
    if(!ok) {remove(part);return GBA_CART_CORRUPT;}
    unsigned char h[192];
    FILE *check=fopen(part,"rb");
    int valid=check && fread(h,1,sizeof(h),check)==sizeof(h) && valid_header(h);
    if(check)fclose(check);
    if(!valid) {remove(part);return GBA_CART_INVALID;}
    if(rename(part,cached_rom)){remove(part);return GBA_CART_IO_ERROR;}
    if(!expected && !zip_cache_matches(path,cached_rom)) {remove(cached_rom);return GBA_CART_CORRUPT;}
    FILE *m=fopen(meta,"wb");
    int written=m && fwrite(identity,1,strlen(identity),m)==strlen(identity);
    if(m && fclose(m))written=0;
    if(!written){remove(meta);remove(cached_rom);return GBA_CART_IO_ERROR;}
    *rom_path=cached_rom; return GBA_CART_OK;
}

gba_cart_result gba_cart_prepare_progress(const char *path,const char **rom_path,bool (*progress)(unsigned,unsigned))
{
#ifdef __3DS__
    gba_cart_id expected;
    bool hit;
    /* One figure for the whole launch: a ZIP's extraction, the cartridge check, then the save bookkeeping. */
    gba_launch_progress_begin(progress);
    gba_cart_result result=gba_cart_prepare_verified(path,rom_path,&expected,&hit,
                                                     progress?gba_launch_progress_extract:NULL);
    if(result==GBA_CART_OK)gba_cart_launch_begin(path,*rom_path,&expected,hit,progress?gba_launch_progress_check:NULL);
    if(hit)gba_launch_progress_quiet();   /* skip preliminary steps until the full check starts */
    return result;
#else
    return prepare(path,rom_path,NULL,NULL,progress);
#endif
}

gba_cart_result gba_cart_prepare_verified(const char *path,const char **rom_path,gba_cart_id *expected,
                                         bool *hit,bool (*progress)(unsigned,unsigned))
{
    *expected=(gba_cart_id){0};
    *hit=false;
    return prepare(path,rom_path,expected,hit,progress);
}

gba_cart_result gba_cart_prepare(const char *path, const char **rom_path)
{
    return prepare(path,rom_path,NULL,NULL,NULL);
}

bool gba_cart_too_large(const char *path)
{
    if (!path) return false;
    unsigned char header[192];
    if (suffix_eq(path, ".gba")) {
        struct stat st;
        return !stat(path,&st) && st.st_size>GBA_CART_MAX_BYTES &&
            gba_cart_header(path,header) && gba_cart_needs_banks(st.st_size,header);
    }
    if (!suffix_eq(path, ".zip")) return false;
    unzFile z=unzOpen64(path); unz_file_info64 fi; unz64_file_pos pos;int has=0;
    if (!z) return false;
    bool big=zip_find(z,&has,&fi,&pos)==GBA_CART_OK && has && !(fi.flag&1) &&
        fi.uncompressed_size>GBA_CART_MAX_BYTES && zip_header(z,&pos,header) &&
        gba_cart_needs_banks(fi.uncompressed_size,header);
    unzClose(z); return big;
}

/* The launch error card shows the line before the newline as its title and wraps the rest. */
#define CART_ERROR_TITLE "Could not start the game\n"
const char *gba_cart_error(gba_cart_result r)
{
    switch(r) {
    case GBA_CART_MULTI_ROM: return CART_ERROR_TITLE "This ZIP contains multiple GBA games. Choose a ZIP with one .gba file.";
    case GBA_CART_TOO_LARGE: return CART_ERROR_TITLE "This cartridge switches between banks to use more than 32 MiB. BreadBox cannot run it yet.";
    case GBA_CART_ARCHIVE_TOO_LARGE: return CART_ERROR_TITLE "The game inside this ZIP expands past 512 MiB. Check that it contains a GBA game.";
    case GBA_CART_UNSUPPORTED: return CART_ERROR_TITLE "Encrypted ZIPs and .7z archives are not supported.";
    case GBA_CART_IO_ERROR: return CART_ERROR_TITLE "Could not read the GBA game or write its cache file. Check the SD card.";
    case GBA_CART_CORRUPT: return CART_ERROR_TITLE "This ZIP is corrupt or could not be extracted completely.";
    case GBA_CART_INVALID: return CART_ERROR_TITLE "This file does not contain a valid GBA game.";
    default: return CART_ERROR_TITLE "Could not prepare the GBA game.";
    }
}

/* Reproduce the 0.9.4 lookup key without trusting its old owner records. */
#define FP_BLOCK 4096u
#define FP_SAMPLES 5u
static void fp32(unsigned char *p, uint32_t v)
{ for(unsigned i=0;i<4;i++)p[i]=(unsigned char)(v>>(8*i)); }
static void sample_chunk(uint32_t samples[FP_SAMPLES], uint32_t size, size_t offset,
                         const unsigned char *data, size_t bytes)
{
    size_t span=size<FP_BLOCK?size:FP_BLOCK;
    for(unsigned i=0;i<FP_SAMPLES;i++) {
        size_t start=(size-span)*i/(FP_SAMPLES-1), end=start+span;
        if(start<offset)start=offset;
        if(end>offset+bytes)end=offset+bytes;
        if(start<end)samples[i]=crc32(samples[i],data+start-offset,end-start);
    }
}
static uint32_t legacy_sample(uint32_t size,const uint32_t samples[FP_SAMPLES])
{
    unsigned char key[32];
    memcpy(key,"BBGBAID1",8);fp32(key+8,size);
    for(unsigned i=0;i<FP_SAMPLES;i++)fp32(key+12+4*i,samples[i]);
    return crc32(0,key,sizeof(key));
}

static bool same_file(const struct stat *a, const struct stat *b)
{
    if(a->st_dev!=b->st_dev || a->st_ino!=b->st_ino || a->st_size!=b->st_size ||
       a->st_ctime!=b->st_ctime || a->st_mtime!=b->st_mtime)return false;
#ifdef __linux__
    return a->st_ctim.tv_nsec==b->st_ctim.tv_nsec && a->st_mtim.tv_nsec==b->st_mtim.tv_nsec;
#else
    return true;
#endif
}

#ifdef __linux__
/* A nanosecond change stamp and inode distinguish same-size in-place edits,
 * including edits whose mtime was restored. FAT supplies neither guarantee. */
typedef struct {
    uint64_t dev,ino,size,ctime,cnsec,mtime,mnsec;
    gba_cart_id id;
    uint32_t checksum;
} host_cache;
static bool cache_key(FILE *f,const char *source,const struct stat *st,host_cache *record,char path[160])
{
    struct statfs fs;
    if(fstatfs(fileno(f),&fs) || (fs.f_type!=EXT4_SUPER_MAGIC && fs.f_type!=BTRFS_SUPER_MAGIC &&
       fs.f_type!=XFS_SUPER_MAGIC && fs.f_type!=TMPFS_MAGIC && fs.f_type!=OVERLAYFS_SUPER_MAGIC))return false;
    if(!st->st_ino || (!st->st_ctim.tv_nsec && !st->st_mtim.tv_nsec))return false;
    memset(record,0,sizeof(*record));
    record->dev=st->st_dev;record->ino=st->st_ino;record->size=st->st_size;
    record->ctime=st->st_ctim.tv_sec;record->cnsec=st->st_ctim.tv_nsec;
    record->mtime=st->st_mtim.tv_sec;record->mnsec=st->st_mtim.tv_nsec;
    uint64_t hash=UINT64_C(14695981039346656037);
    const unsigned char *p=(const void *)record;
    for(size_t i=0;i<offsetof(host_cache,id);i++)hash=(hash^p[i])*UINT64_C(1099511628211);
    /* Two successive ZIP extracts can have distinct names but reuse the
     * same inode, size and coarse timestamps after the first is evicted. */
    for(p=(const unsigned char *)source;*p;p++)hash=(hash^*p)*UINT64_C(1099511628211);
    char stem[17];snprintf(stem,sizeof(stem),"%016llx",(unsigned long long)hash);
    bbp_path(path,160,BBP_ID_CACHE,BBP_GAME(GBA_SYSTEM_ID,stem),0,".crc-fletcher64");
    return true;
}
static bool identity_cache_read(const char *path,const host_cache *key,gba_cart_id *id)
{
    host_cache disk;
    FILE *f=fopen(path,"rb");
    if(!f)return false;
    bool ok=fread(&disk,1,sizeof(disk),f)==sizeof(disk) && fgetc(f)==EOF && !ferror(f);
    if(fclose(f))ok=false;
    if(!ok || memcmp(&disk,key,offsetof(host_cache,id)) || disk.id.size!=gba_cart_mapped_bytes(key->size) ||
       disk.checksum!=(uint32_t)crc32(0,(const void *)&disk,offsetof(host_cache,checksum)))return false;
    *id=disk.id;
    return true;
}
static void identity_cache_write(const char *path,host_cache *record,const gba_cart_id *id)
{
    char id_dir[160];
    bbp_path(id_dir,sizeof(id_dir),BBP_ID_CACHE_DIR,BBP_GAME(GBA_SYSTEM_ID,NULL),0,NULL);
    const char *dirs[]={BBP_PARENT_DIR,BBP_ROOT,BBP_CACHE_DIR,id_dir};
    for(size_t i=0;i<sizeof(dirs)/sizeof(*dirs);i++)
        if(mkdir(dirs[i],0777) && errno!=EEXIST)return;
    record->id=*id;
    record->checksum=crc32(0,(const void *)record,offsetof(host_cache,checksum));
    char tmp[176];snprintf(tmp,sizeof(tmp),"%s.XXXXXX",path);
    int fd=mkstemp(tmp);
    if(fd<0)return;
    FILE *f=fdopen(fd,"wb");
    bool ok=f && fwrite(record,1,sizeof(*record),f)==sizeof(*record) && !fflush(f) && !fsync(fd);
    if(f ? fclose(f) : close(fd))ok=false;
    if(!ok || rename(tmp,path))unlink(tmp);
}
#endif

/* FAT paths can have coarse timestamps. Before reusing a hint, check the
 * old five-window key for raw cartridges and an equivalent key over the ZIP
 * container. Looking at a ZIP hint never opens its compressed member. */
typedef struct {
    char path[512];
    uint64_t size, stamp;
    uint32_t sample;
    gba_cart_id cart;
    uint32_t dense;      /* header, one window per MiB and the tail: checked before a launch */
    uint64_t verified;   /* time() of the full check that wrote this record */
    uint32_t checksum;
} path_cache;

/* Keep existing hint-v2 records readable. A new ZIP hint also seals the
 * extracted copy's timestamp with the same validated cartridge identity. */
typedef struct {
    uint64_t stamp;
    uint32_t seal;
} extract_proof;

static uint32_t extract_seal(const path_cache *cache, uint64_t stamp)
{
    return crc32(cache->checksum, (const void *)&stamp, sizeof(stamp));
}

/* Keep the last verified SD record across the return from a game to Home.
 * The low-priority preview worker and the launch thread can both use it.
 * A busy record is a cache miss, so neither thread waits on the other. */
static path_cache last_hint;
static unsigned hint_busy;

static bool recall_hint(const char *path,path_cache *cache)
{
    if(__atomic_exchange_n(&hint_busy,1,__ATOMIC_ACQUIRE))return false;
    bool match=!strcmp(last_hint.path,path);
    if(match)*cache=last_hint;
    __atomic_store_n(&hint_busy,0,__ATOMIC_RELEASE);
    return match;
}

/* A launch's hint waiting to be written (gba_cart_remember_later) lives in last_hint until then. */
static bool hint_pending BB_LATE_BSS;
static uint64_t pending_extract BB_LATE_BSS;
static void retain_hint(const path_cache *cache)
{
    if(__atomic_exchange_n(&hint_busy,1,__ATOMIC_ACQUIRE))return;
    /* another cartridge's record never replaces a hint still to be written */
    if(!__atomic_load_n(&hint_pending,__ATOMIC_ACQUIRE) || !strcmp(cache->path,last_hint.path))last_hint=*cache;
    __atomic_store_n(&hint_busy,0,__ATOMIC_RELEASE);
}

static bool path_cache_name(const char *path, char name[160])
{
    if(!gba_cart_is_path(path) || strlen(path)>=sizeof(((path_cache *)0)->path))return false;
    uint64_t hash=UINT64_C(14695981039346656037);
    for(const unsigned char *p=(const void *)path;*p;p++)hash=(hash^*p)*UINT64_C(1099511628211);
    char stem[17];snprintf(stem,sizeof(stem),"%016llx",(unsigned long long)hash);
    return bbp_path(name,160,BBP_ID_CACHE,BBP_GAME(GBA_SYSTEM_ID,stem),0,".hint-v2")<160;
}

static bool read_hint(const char *name,const char *path,path_cache *cache,uint64_t *stamp,bool *missing)
{
    FILE *f=fopen(name,"rb");
    if(missing)*missing=!f && errno==ENOENT;
    if(!f)return false;
    extract_proof proof={0};
    bool ok=fread(cache,1,sizeof(*cache),f)==sizeof(*cache);
    size_t extra=ok ? fread(&proof,1,sizeof(proof),f) : 0;
    ok=ok && (!extra || (extra==sizeof(proof) && proof.stamp && proof.seal==extract_seal(cache,proof.stamp))) &&
        fgetc(f)==EOF && !ferror(f);
    if(stamp)*stamp=ok ? proof.stamp : 0;
    if(fclose(f))ok=false;
    return ok && memchr(cache->path,0,sizeof(cache->path)) && !strcmp(cache->path,path) &&
        cache->checksum==crc32(0,(const void *)cache,offsetof(path_cache,checksum)) &&
        cache->cart.size>=192 && cache->cart.size<=GBA_CART_MAX_BYTES && valid_header(cache->cart.header);
}

/* Strict sampled hint (header, one window in the middle of every MiB, tail,
 * and 7-day full-check expiry). Used by launches, settings, library peers and
 * cached-ZIP checks. Cold: must not move pinned code. */
#define FP_DENSE_STRIDE (1024u*1024u)
#define FP_FULL_CHECK_SECONDS (7*24*60*60)
static PSX3D_COLD bool dense_windows(int fd,uint64_t size,size_t span,unsigned char *buf,uint32_t *dense)
{
    uint64_t last=size-span;
    unsigned char length[8];
    for(unsigned i=0;i<8;i++)length[i]=(unsigned char)(size>>(8*i));
    uint32_t crc=crc32(crc32(0,NULL,0),length,sizeof(length));
    for(uint64_t at=0;;) {
        if(at>LONG_MAX || lseek(fd,(off_t)at,SEEK_SET)!=(off_t)at || read(fd,buf,span)!=(ssize_t)span)return false;
        crc=crc32(crc,buf,span);
        if(at==last)break;
        uint64_t next=at?at+FP_DENSE_STRIDE:FP_DENSE_STRIDE/2;
        at=next<last?next:last;
    }
    *dense=crc;
    return true;
}
static bool disk_sample(const char *path,uint64_t size,uint64_t stamp,uint32_t *sample,uint32_t *dense)
{
    if(!size)return false;
    /* The five absolute offsets are known. Avoid newlib's seek readahead
     * and extra file-size lookup before reading these short windows. */
    int fd=open(path,O_RDONLY);
    if(fd<0)return false;
    bool ok=true;
    if(stamp) {
        struct stat st;
        ok=!fstat(fd,&st) && (uint64_t)st.st_size==size && gba_sd_stamp(path,&st)==stamp;
    }
    if(suffix_eq(path,".gba"))size=gba_cart_mapped_bytes(size);
    if(size>UINT32_MAX)ok=false;
    unsigned char buf[FP_BLOCK];
    uint32_t windows[FP_SAMPLES];
    size_t span=size<sizeof(buf)?(size_t)size:sizeof(buf);
    for(unsigned i=0;ok && i<FP_SAMPLES;i++) {
        uint64_t at=(size-span)*i/(FP_SAMPLES-1);
        ok=!CART_READ_CANCELED() && at<=LONG_MAX && lseek(fd,(off_t)at,SEEK_SET)==(off_t)at &&
           !CART_READ_CANCELED() && read(fd,buf,span)==(ssize_t)span;
        if(ok)windows[i]=crc32(0,buf,span);
    }
    if(ok && dense)ok=dense_windows(fd,size,span,buf,dense);
    if(close(fd))ok=false;
    if(ok)*sample=legacy_sample((uint32_t)size,windows);
    return ok;
}

static PSX3D_COLD bool hint_matches(const char *path,const path_cache *cache,bool strict)
{
    uint32_t sample,dense;
    if(!cache->stamp)return false;
    if(strict) {
        time_t now=time(NULL);
        if(!cache->verified || now==(time_t)-1 || (uint64_t)now<cache->verified ||
           (uint64_t)now-cache->verified>FP_FULL_CHECK_SECONDS)return false;
    }
    return disk_sample(path,cache->size,cache->stamp,&sample,strict?&dense:NULL) &&
        sample==cache->sample && (!strict || dense==cache->dense);
}

static bool cached(const char *path,gba_cart_id *id,bool strict,uint64_t *extract_stamp)
{
    char name[160];
    path_cache cache,recent={0};
    if(!path_cache_name(path,name))return false;
    if(!extract_stamp && recall_hint(path,&recent) && hint_matches(path,&recent,strict)) {
        *id=recent.cart;
        return true;
    }
    if(!read_hint(name,path,&cache,extract_stamp,NULL) ||
       (cache.size==recent.size && cache.stamp==recent.stamp && cache.sample==recent.sample &&
        cache.dense==recent.dense && cache.verified==recent.verified) ||
       !hint_matches(path,&cache,strict))return false;
    retain_hint(&cache);
    *id=cache.cart;
    return true;
}

bool gba_cart_cached(const char *path,gba_cart_id *id)
{
    return cached(path,id,false,NULL);
}

bool gba_cart_cached_for_launch(const char *path,gba_cart_id *id)
{
    return cached(path,id,true,NULL);
}

/* Stage, read back and put a hint in place. missing: the hint's first read
 * found no such file, so there is no current hint to keep as .bak and nothing to look up again (each lookup walks
 * cache/gba-id, which holds a hint per cartridge ever checked, before a GBA game's first frame). The folders are made
 * only when the stage cannot be created for want of them. A .bak an older interrupted write left beside a missing hint is
 * never read; the next rewrite of the hint removes it. */
static __attribute__((noinline, section(".bb_menu.text.sd_write_hint"))) void write_hint(const char *name,const char *path,const path_cache *cache,uint64_t extract_stamp,
                                    bool missing)
{
    char tmp[176],bak[176];
    struct stat st;
    path_cache old;
    uint64_t old_stamp;
    snprintf(tmp,sizeof(tmp),"%s.tmp",name);
    snprintf(bak,sizeof(bak),"%s.bak",name);
    FILE *f=fopen(tmp,"wb");
    if(!f && errno==ENOENT) {
        char id_dir[160];
        bbp_path(id_dir,sizeof(id_dir),BBP_ID_CACHE_DIR,BBP_GAME(GBA_SYSTEM_ID,NULL),0,NULL);
        const char *dirs[]={BBP_PARENT_DIR,BBP_ROOT,BBP_CACHE_DIR,id_dir};
        for(size_t i=0;i<sizeof(dirs)/sizeof(*dirs);i++)
            if(mkdir(dirs[i],0777) && errno!=EEXIST)return;
        f=fopen(tmp,"wb");
    }
    if(!f)return;
    bool ok=fwrite(cache,1,sizeof(*cache),f)==sizeof(*cache);
    if(ok && extract_stamp){
        extract_proof proof={0};
        proof.stamp=extract_stamp;
        proof.seal=extract_seal(cache,extract_stamp);
        ok=fwrite(&proof,1,sizeof(proof),f)==sizeof(proof);
    }
    if(fclose(f))ok=false;
    if(!ok || !read_hint(tmp,path,&old,&old_stamp,NULL) || old_stamp!=extract_stamp){remove(tmp);return;}
    if(missing) {
        if(!rename(tmp,name))retain_hint(cache);
        else remove(tmp);
        return;
    }
    if(!stat(name,&st)) {
        remove(bak);
        if(rename(name,bak)){remove(tmp);return;}
    } else if(errno!=ENOENT){remove(tmp);return;}
    if(rename(tmp,name))rename(bak,name);
    else {retain_hint(cache);remove(bak);}
}

/* The record a hint keeps for a verified cartridge: its size, SD time and sampled windows now (and, for a ZIP, the
 * extracted copy's SD time). False: no hint for it (not a cartridge path, changed, unreadable). */
static BB_MENU_CODE bool hint_record(const char *path,const gba_cart_id *id,const char *extract,path_cache *cache,
                                     uint64_t *extract_stamp)
{
    char name[160];
    struct stat st;
    *cache=(path_cache){0};
    *extract_stamp=0;
    if(!path_cache_name(path,name) || stat(path,&st))return false;
    strcpy(cache->path,path);
    cache->size=st.st_size;
    cache->stamp=gba_sd_stamp(path,&st);
    if(!cache->stamp)return false;
    if(suffix_eq(path,".gba") && gba_cart_mapped_bytes(cache->size)!=id->size)return false;
    if(!disk_sample(path,cache->size,cache->stamp,&cache->sample,&cache->dense))return false;
    /* A raw file must still be the one just verified. */
    if(suffix_eq(path,".gba") && cache->sample!=id->sample)return false;
    time_t now=time(NULL);
    if(now==(time_t)-1)return false;
    cache->verified=(uint64_t)now;
    cache->cart=*id;
    cache->checksum=crc32(0,(const void *)cache,offsetof(path_cache,checksum));
    if(extract) {
        struct stat copy;
        if(stat(extract,&copy) || (uint64_t)copy.st_size!=id->size)return false;
        *extract_stamp=gba_sd_stamp(extract,&copy);
        if(!*extract_stamp)return false;
    }
    return true;
}

/* Puts a record on the card unless the same one is there. */
static BB_MENU_CODE void store_hint(const path_cache *cache,uint64_t extract_stamp)
{
    char name[160];
    path_cache old;
    uint64_t old_stamp;
    bool missing;
    if(!path_cache_name(cache->path,name))return;
    /* Setup can overlap a settings or shortcut lookup. Never share a staging file or
     * block a menu on a cache write. Losing a hint only costs a future full read. */
    static unsigned storing BB_LATE_BSS;
    if(__atomic_exchange_n(&storing,1,__ATOMIC_ACQUIRE))return;
    bool exists=read_hint(name,cache->path,&old,&old_stamp,&missing);
    if(exists && extract_stamp==old_stamp && !memcmp(cache,&old,sizeof(old)))retain_hint(&old);
    else write_hint(name,cache->path,cache,extract_stamp,missing);
    __atomic_store_n(&storing,0,__ATOMIC_RELEASE);
}

static void remember(const char *path,const gba_cart_id *id,const char *extract)
{
    path_cache cache;
    uint64_t extract_stamp;
    if(hint_record(path,id,extract,&cache,&extract_stamp))store_hint(&cache,extract_stamp);
}

/* A launch's hint, off the launch path: the record is taken now (the file as just verified) and kept in memory;
 * gba_cart_hint_flush writes it after the game (bb_after_game.h). Lost before that, by a power cut: the next launch checks
 * the whole cartridge again, and nothing else changes (no save depends on a hint). */
BB_MENU_CODE void gba_cart_remember_later(const char *path,const char *extract,const gba_cart_id *id)
{
    path_cache cache;
    uint64_t extract_stamp;
    if(!hint_record(path,id,extract,&cache,&extract_stamp))return;
    if(__atomic_exchange_n(&hint_busy,1,__ATOMIC_ACQUIRE))return;   /* a reader holds it: no hint this time */
    last_hint=cache;
    pending_extract=extract_stamp;
    __atomic_store_n(&hint_pending,true,__ATOMIC_RELEASE);
    __atomic_store_n(&hint_busy,0,__ATOMIC_RELEASE);
}

/* Writes the hint gba_cart_remember_later kept, once. Any thread: the launch thread never runs alongside it. */
BB_MENU_CODE void gba_cart_hint_flush(void)
{
    if(!__atomic_load_n(&hint_pending,__ATOMIC_ACQUIRE))return;
    path_cache cache;
    uint64_t extract_stamp=0;
    bool taken=false;
    for(unsigned tries=0;!taken && tries<200;tries++) {
        if(!__atomic_exchange_n(&hint_busy,1,__ATOMIC_ACQUIRE)) {
            cache=last_hint;
            extract_stamp=pending_extract;
            taken=true;
            __atomic_store_n(&hint_busy,0,__ATOMIC_RELEASE);
        }
#ifdef __3DS__
        else svcSleepThread(1000000LL);
#endif
    }
    if(!taken) {bb_after_game_post(gba_cart_hint_flush);return;}   /* still pending: the next return tries again */
    store_hint(&cache,extract_stamp);
    __atomic_store_n(&hint_pending,false,__ATOMIC_RELEASE);
}

void gba_cart_remember(const char *path,const gba_cart_id *id)
{
    remember(path,id,NULL);
}

void gba_cart_remember_archive(const char *path,const char *extract,const gba_cart_id *id)
{
    remember(path,id,extract);
}

BB_MENU_CODE bool gba_cart_identify_peer_cancel(const char *path,gba_cart_id *id,bool (*cancel)(void *),void *arg)
{
    if(gba_cart_cached_for_launch(path,id))return true;
    if(!gba_cart_identify_cancel(path,id,cancel,arg))return false;
    gba_cart_remember(path,id);
    return true;
}

bool gba_cart_identify_peer(const char *path,gba_cart_id *id)
{
    return gba_cart_identify_peer_cancel(path,id,NULL,NULL);
}

static size_t raw_read(void *arg,unsigned char *data,size_t bytes)
{ return fread(data,1,bytes,arg); }
static size_t member_read(void *arg,unsigned char *data,size_t bytes)
{
    int n=unzReadCurrentFile(arg,data,(unsigned)bytes);
    return n>0?(size_t)n:0;
}
/* CRC-32 preserves exact legacy lookup. Fletcher-64 weights all the
 * little-endian 32-bit words independently of the CRC polynomial. */
struct gba_cart_hash {
    gba_cart_id id;
    uint32_t samples[FP_SAMPLES];
    uint32_t offset, pending, pending_bytes;
    uint32_t sum, weighted;
};

gba_cart_hash *gba_cart_hash_start(uint32_t size)
{
    if(size<192 || size>GBA_CART_MAX_BYTES)return NULL;
    gba_cart_hash *hash=calloc(1,sizeof(*hash));
    if(hash)hash->id.size=size;
    return hash;
}

static void fletcher_words(gba_cart_hash *hash,const unsigned char *data,size_t words)
{
    uint64_t sum=hash->sum,weighted=hash->weighted;
    while(words) {
        size_t batch=words<256?words:256;
        words-=batch;
        while(batch--) {
            uint32_t word;
            memcpy(&word,data,4);
#if __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
            word=__builtin_bswap32(word);
#endif
            sum+=word;
            weighted+=sum;
            data+=4;
        }
        sum=(sum & UINT32_MAX)+(sum>>32);
        weighted=(weighted & UINT32_MAX)+(weighted>>32);
    }
    hash->sum=sum>=UINT32_MAX?sum-UINT32_MAX:sum;
    hash->weighted=weighted>=UINT32_MAX?weighted-UINT32_MAX:weighted;
}

static void fletcher_add(gba_cart_hash *hash,const unsigned char *data,size_t count)
{
    while(count && hash->pending_bytes) {
        hash->pending|=(uint32_t)*data++<<(8*hash->pending_bytes++);
        count--;
        if(hash->pending_bytes==4) {
            unsigned char word[4];fp32(word,hash->pending);fletcher_words(hash,word,1);
            hash->pending=hash->pending_bytes=0;
        }
    }
    fletcher_words(hash,data,count/4);
    data+=count-(count%4);
    for(size_t i=0;i<count%4;i++)hash->pending|=(uint32_t)data[i]<<(8*hash->pending_bytes++);
}

static BB_MENU_CODE bool cart_hash_add(gba_cart_hash *hash,const void *bytes,size_t count,bool checksum)
{
    if(!hash || count>hash->id.size-hash->offset)return false;
    const unsigned char *data=bytes;
    if(hash->offset<sizeof(hash->id.header)) {
        size_t take=sizeof(hash->id.header)-hash->offset;
        memcpy(hash->id.header+hash->offset,data,count<take?count:take);
    }
    if(checksum)hash->id.crc=crc32(hash->id.crc,data,count);
    sample_chunk(hash->samples,hash->id.size,hash->offset,data,count);
    fletcher_add(hash,data,count);
    hash->offset+=count;
    return true;
}

bool gba_cart_hash_add(gba_cart_hash *hash,const void *bytes,size_t count)
{
    return cart_hash_add(hash,bytes,count,true);
}

static BB_MENU_CODE bool cart_hash_finish(gba_cart_hash *hash,gba_cart_id *id,const uint32_t *verified_crc)
{
    bool ok=hash && id && hash->offset==hash->id.size && valid_header(hash->id.header);
    if(ok) {
        if(hash->pending_bytes) {
            unsigned char word[4];fp32(word,hash->pending);fletcher_words(hash,word,1);
        }
        gba_cart_id *result=&hash->id;
        if(verified_crc)result->crc=*verified_crc;
        result->sample=legacy_sample(result->size,hash->samples);
        fp32(result->digest,result->crc);
        fp32(result->digest+4,hash->weighted);
        fp32(result->digest+8,hash->sum);
        fp32(result->digest+12,result->size);
        memcpy(result->digest+16,"BBGBACRCFLETCH64",16);
        *id=*result;
    }
    free(hash);
    return ok;
}

bool gba_cart_hash_finish(gba_cart_hash *hash,gba_cart_id *id)
{
    return cart_hash_finish(hash,id,NULL);
}

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#ifdef __3DS__
extern bool bb_slot_check_poll(unsigned done,unsigned total);
#else
extern bool bb_slot_check_poll(unsigned done,unsigned total) __attribute__((weak));
#endif
typedef struct { unsigned done,total; bool back; } menu_read;
static BB_MENU_CODE bool menu_cancel(void *arg)
{
    menu_read *m=arg;
    return m->back=!bb_slot_check_poll(m->done,m->total);
}
static BB_MENU_CODE bool checkpoint(unsigned done,unsigned total HASH_CANCEL_PARAMS)
{
    if(cancel==menu_cancel) {
        menu_read *m=arg;
        m->done=done;
        m->total=total;
    }
    return HASH_CANCELLED;
}
#else
#define checkpoint(...) HASH_CANCELLED
#endif

static bool hash_cart(void *source,size_t (*read)(void *,unsigned char *,size_t),gba_cart_id *id,
                      uint64_t member_size HASH_CANCEL_PARAMS)
{
    const size_t chunk=256*1024;
    unsigned char *buf=malloc(chunk);
    if(!buf)return false;
    gba_cart_hash *hash=gba_cart_hash_start(id->size);
    bool ok=hash!=NULL;
    for(size_t total=0;ok && total<id->size;) {
        size_t bytes=id->size-total<chunk?id->size-total:chunk;
        /* The first block already contains the header. Never drain the mapped window for a banked video. */
        ok=!checkpoint(total,read==raw_read?id->size:(unsigned)member_size HASH_CANCEL_ARGS) &&
           read(source,buf,bytes)==bytes &&
           (total || !gba_cart_needs_banks(member_size,buf)) && gba_cart_hash_add(hash,buf,bytes);
        total+=bytes;
    }
    free(buf);
    return gba_cart_hash_finish(hash,ok?id:NULL);
}

static bool hash_zip(const char *path,gba_cart_id *id HASH_CANCEL_PARAMS)
{
    struct stat before,after;
    if(stat(path,&before))return false;
    unzFile zip=open_read_zip(path);
    if(!zip)return false;
    unz_file_info64 info;
    unz64_file_pos pos;
    int has=0;
    bool ok=zip_find(zip,&has,&info,&pos)==GBA_CART_OK && has && !(info.flag&1) &&
        info.uncompressed_size>=192 && info.uncompressed_size<=ARCHIVE_ROM_LIMIT &&
        unzGoToFilePos64(zip,&pos)==UNZ_OK && unzOpenCurrentFile(zip)==UNZ_OK;
    if(ok) {
        memset(id,0,sizeof(*id));
        uint32_t mapped=gba_cart_mapped_bytes(info.uncompressed_size);
        id->size=mapped;
        ok=hash_cart(zip,member_read,id,info.uncompressed_size HASH_CANCEL_ARGS);
        /* CRC validation needs the complete ZIP member, including ignored bytes. */
        unsigned char tail[4096];
        uint64_t remaining=info.uncompressed_size-mapped;
        while(ok && remaining) {
            unsigned count=remaining<sizeof(tail)?(unsigned)remaining:sizeof(tail);
            ok=!checkpoint(info.uncompressed_size-remaining,info.uncompressed_size HASH_CANCEL_ARGS) &&
                unzReadCurrentFile(zip,tail,count)==(int)count;
            remaining-=count;
        }
        if(ok)ok=unzReadCurrentFile(zip,tail,1)==0 &&
            (mapped!=info.uncompressed_size || id->crc==info.crc);
        if(unzCloseCurrentFile(zip)!=UNZ_OK)ok=false;
    }
    if(unzClose(zip)!=UNZ_OK)ok=false;
    return ok && !stat(path,&after) && same_file(&before,&after);
}

static bool hash_stored_prefix(unzFile zip, unz64_file_pos *pos, gba_cart_id *id)
{
    if (unzGoToFilePos64(zip,pos)!=UNZ_OK || unzOpenCurrentFile(zip)!=UNZ_OK)
        return false;
    *id=(gba_cart_id){.size=GBA_CART_MAX_BYTES};
    bool ok=hash_cart(zip,member_read,id,id->size HASH_NO_CANCEL);
    return unzCloseCurrentFile(zip)==UNZ_OK && ok;
}

BB_MENU_CODE bool gba_cart_identify_cancel(const char *path,gba_cart_id *id HASH_CANCEL_PARAMS)
{
    if(HASH_CANCELLED)return false;
    if(suffix_eq(path,".zip"))return hash_zip(path,id HASH_CANCEL_ARGS);
    if(!suffix_eq(path,".gba"))return false;
    FILE *f=fopen(path,"rb");
    if(!f)return false;
    struct stat before,after;
    bool ok=!fstat(fileno(f),&before) && before.st_size>=192;
    memset(id,0,sizeof(*id));
#ifdef __linux__
    host_cache record;char cache[160];
    bool can_cache=ok && cache_key(f,path,&before,&record,cache);
    bool hit=can_cache && identity_cache_read(cache,&record,id);
#else
    const bool hit=false;
#endif
    if(ok && !hit) {
        id->size=gba_cart_mapped_bytes(before.st_size);
        ok=hash_cart(f,raw_read,id,before.st_size HASH_CANCEL_ARGS) &&
            (before.st_size>GBA_CART_MAX_BYTES || fgetc(f)==EOF) && !ferror(f);
    }
    if(ok)ok=!fstat(fileno(f),&after) && same_file(&before,&after) &&
             !stat(path,&after) && same_file(&before,&after);
    if(fclose(f))ok=false;
#ifdef __linux__
    if(ok && can_cache && !hit)identity_cache_write(cache,&record,id);
#endif
    return ok;
}

bool gba_cart_identify(const char *path,gba_cart_id *id)
{
    return gba_cart_identify_cancel(path,id,NULL,NULL);
}

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS

/* Only this menu's last full read can be reused. A persistent preview, even one
 * loaded into last_hint, cannot supply this answer. Never publish a menu hint
 * to the launch, extraction or save code. */
BB_MENU_CODE int gba_cart_menu_check(const char *path,gba_cart_id *id,bool launch)
{
#ifndef __3DS__
    if(!bb_slot_check_poll)return gba_cart_identify(path,id);
#endif
#ifdef __3DS__
    /* The library worker's read-only look never draws or polls input: its own cancel ends the read. */
    if(safe_read_bound())return gba_cart_identify_cancel(path,id,safe_read_cancelled,NULL)?1:0;
#endif
    static path_cache *recent BB_LATE_BSS;
    menu_read m={.total=1};
    if(menu_cancel(&m))return -1;
    if(!launch && recent && !strcmp(recent->path,path) && hint_matches(path,recent,true)) {
        *id=recent->cart;
        return menu_cancel(&m)?-1:1;
    }
    if(!gba_cart_identify_cancel(path,id,menu_cancel,&m))return m.back?-1:0;
    if(!recent)recent=malloc(sizeof *recent);
    uint64_t unused;
    if(recent && !hint_record(path,id,NULL,recent,&unused))recent->path[0]=0;
    m.done=m.total;
    return menu_cancel(&m)?-1:1;
}

/* Fast owner proof for an existing .rom-owner record: opens path once, verifies mapped size,
 * 192-byte header (inside window 0), and the 5-window legacy sample (~20 KiB total read). */
BB_MENU_CODE bool gba_cart_sample_matches(const char *path,const gba_cart_id *expected)
{
    if(!path || !expected || !suffix_eq(path,".gba") || expected->size<192)return false;
    int fd=open(path,O_RDONLY);
    if(fd<0)return false;
    struct stat st;
    bool ok=!fstat(fd,&st) && S_ISREG(st.st_mode) && (uint64_t)st.st_size>=192 &&
        gba_cart_mapped_bytes((uint64_t)st.st_size)==expected->size;
    unsigned char buf[FP_BLOCK];
    uint32_t windows[FP_SAMPLES];
    uint32_t size=expected->size;
    size_t span=size<sizeof(buf)?(size_t)size:sizeof(buf);
    for(unsigned i=0;ok && i<FP_SAMPLES;i++) {
        uint64_t at=(uint64_t)(size-span)*i/(FP_SAMPLES-1);
        ok=at<=LONG_MAX && lseek(fd,(off_t)at,SEEK_SET)==(off_t)at && read(fd,buf,span)==(ssize_t)span;
        if(ok && i==0 && memcmp(buf,expected->header,192))ok=false;
        if(ok)windows[i]=crc32(0,buf,span);
    }
    if(close(fd))ok=false;
    return ok && legacy_sample(size,windows)==expected->sample;
}
#endif

bool gba_cart_fingerprint(const char *path,unsigned char h[192],uint32_t *crc)
{
    gba_cart_id id;
    if(!gba_cart_identify(path,&id))return false;
    memcpy(h,id.header,sizeof(id.header));*crc=id.crc;
    return true;
}
bool gba_cart_index_fingerprint(const char *path,unsigned char h[192],uint32_t *crc)
{ return gba_cart_fingerprint(path,h,crc); }
