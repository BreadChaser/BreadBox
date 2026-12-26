#include "ui_format.h"
#include "gb_cart.h"
#include <stdio.h>
#ifdef BB_RESIDENT_MODULE_BUILD
#include "cold_code.h"
#include "bb_folders_shim.h"
#endif
enum { WINDOW_BYTES=512, WINDOWS=8 };
/* The key is a fingerprint of the size and eight 512-byte windows spread over the file (the first covers the
 * header, the last the end), so listing a library reads a few kilobytes per cartridge and never the whole file.
 * Two files that differ only between the windows share a key; their states differ by the full-content CRC the
 * runner records, so one never loads the other's. */
typedef bool (*window_reader)(void *context, uint64_t offset, uint8_t *out, size_t bytes);

static size_t window_offset(size_t size,unsigned i)
{
 return i==WINDOWS-1?size-WINDOW_BYTES:size/WINDOWS*i/WINDOW_BYTES*WINDOW_BYTES;
}

static bool fingerprint(window_reader read, void *context, uint64_t size, char key[BB_KEY_LEN])
{
 uint8_t window[WINDOW_BYTES];
 uint32_t crc = bb_gb_crc32(0, "BBGBID01", 8);
 uint8_t length[4] = {(uint8_t)size, (uint8_t)(size >> 8), (uint8_t)(size >> 16), (uint8_t)(size >> 24)};
 crc = bb_gb_crc32(crc, length, sizeof(length));
 for(unsigned i = 0; i < WINDOWS; ++i) {
  uint64_t offset = window_offset(size,i);
  if(!read(context, offset, window, sizeof(window)))
   return false;
  crc = bb_gb_crc32(crc, window, sizeof(window));
 }
 snprintf(key, BB_KEY_LEN, "GB-%08lX", (unsigned long)crc);
 return true;
}


#if !defined(BB_RESIDENT_MODULE_BUILD) && (defined(__3DS__) || defined(BB_CART_ZIP_TEST))
#include "gb_cart.h"
#include "cold_code.h"
#include "../common/cart_identity.h"
#include "cart_list_key.h"
#include "bb_forwarder_identity.h"
#include <stdlib.h>
#if defined(BB_USE_FOLDERS_MODULE) && BB_NEW_GAME_FOLDERS
BB_MENU_OBJECT;
#endif

/* A probe stops after 512 bytes. Continue hashes a chunk at a time. Play
 * inflates directly into the core's destination, with no staging image. */
static bool zip_read(uint8_t *windows,const char *path,bb_gb_member *m,void *dst,size_t capacity,
                    bb_gb_digest *digest,bool (*cancel)(void *),void *arg)
{
 unz_file_info64 info={0};
 unzFile z=cart_zip_open(path,true,m->leaf,&info);
 if(!z)return false;
 bool ok=false;
 if(info.uncompressed_size<16384 || info.uncompressed_size>BB_GB_ROM_MAX ||
    info.uncompressed_size%16384 || info.compressed_size>BB_GB_ROM_MAX+65536u ||
    (dst && capacity!=info.uncompressed_size) || unzOpenCurrentFile(z)!=UNZ_OK)goto done;
 m->size=(size_t)info.uncompressed_size;
 m->crc=(uint32_t)info.crc;
 enum { CHUNK=16384 };
 unsigned char *chunk=digest && !dst?malloc(CHUNK):NULL;
 if(digest)bb_gb_digest_begin(digest,m->size);
 size_t limit=digest?m->size:sizeof m->head;
 for(size_t at=0;at<limit;){
  unsigned want=limit-at<CHUNK?(unsigned)(limit-at):CHUNK;
  unsigned char *out=dst?(unsigned char *)dst+at:digest?chunk:m->head;
  if(!out || (cancel && cancel(arg)) || unzReadCurrentFile(z,out,want)!=(int)want)goto close_member;
  if(digest){
   if(!at)memcpy(m->head,out,sizeof m->head);
   if(windows)for(unsigned i=0;i<WINDOWS;i++){
    size_t offset=window_offset(m->size,i);
    if(offset>=at && offset<at+want)memcpy(windows+i*WINDOW_BYTES,out+(offset-at),WINDOW_BYTES);
   }
   bb_gb_digest_add(digest,out,want);
  }
  at+=want;
 }
 ok=bb_gb_accepts(m->head,m->size) && (!digest || (digest->crc==m->crc && unzReadCurrentFile(z,chunk?chunk:m->head,1)==0));
close_member:
 free(chunk);
 if(unzCloseCurrentFile(z)!=UNZ_OK)ok=false;
done:
 return unzClose(z)==UNZ_OK && ok;
}

bool bb_gb_zip_read(const char *path,bb_gb_member *m,void *dst,size_t capacity,
                    bb_gb_digest *digest,bool (*cancel)(void *),void *arg)
{
 return zip_read(NULL,path,m,dst,capacity,digest,cancel,arg);
}

static bool next_window(void *context,uint64_t offset,uint8_t *out,size_t bytes)
{
 (void)offset;
 uint8_t **at=context;
 memcpy(out,*at,bytes);
 *at+=bytes;
 return true;
}

typedef struct {
 bb_gb_digest digest;
 char sampled[BB_KEY_LEN];
 uint8_t head[512];
} gb_identity;

typedef struct { const char *path; gb_identity *result; } gb_request;

static bool gb_compute(void *data,bb_cart_cancel cancel,void *arg)
{
 gb_request *request=data;
 gb_identity *id=request->result;
 bb_gb_member member;
 uint8_t *windows=malloc(WINDOWS*WINDOW_BYTES),*at=windows;
 bool ok=windows && zip_read(windows,request->path,&member,NULL,0,&id->digest,cancel,arg) &&
         fingerprint(next_window,&at,member.size,id->sampled);
 if(ok)memcpy(id->head,member.head,sizeof id->head);
 free(windows);
 return ok;
}

/* A negative result leaves the ordinary file path to the resident reader. */
int bb_gb_archive(const char *path,gb_zip_op op,void *out,void *aux,size_t cap,
                  bool (*cancel)(void *),void *arg)
{
 if(!bb_gb_zip_path(path))return -1;
 bb_gb_member m;
 static cart_cache cache BB_MENU_BSS;
 if(op==GB_ZIP_SAMPLE || op==GB_ZIP_HOME || op==GB_ZIP_KEY){
  gb_identity id;
  gb_request request={path,&id};
  if(!cart_identity(&cache,path,true,&id,sizeof id,gb_compute,&request,cancel,arg))return 0;
  if(op==GB_ZIP_KEY)return bb_gb_digest_key(&id.digest,out,aux);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
  if(aux)bb_gb_caption_read(id.head,aux);
#endif
  if(op==GB_ZIP_SAMPLE){
   bb_content_id *sample=out;
   strcpy(sample->key,id.sampled);
   sample->crc=0;
   return 1;
  }
  gb_zip_home *home=out;
  if(home->sampled)strcpy(home->sampled,id.sampled);
  return bb_gb_digest_key(&id.digest,home->key,home->crc);
 }
 if(!zip_read(NULL,path,&m,NULL,0,NULL,cancel,arg))return 0;
 switch(op){
 default:return 0;
 case GB_ZIP_ARENA:*(size_t *)out=bb_gb_arena_bytes_from(m.head,m.size);break;
 case GB_ZIP_COLOR:return (m.head[0x143]&0x80)!=0;
 case GB_ZIP_TITLE:bb_gb_title_from_name(m.leaf,out,cap);break;
 case GB_ZIP_PROBE:{
  bb_entry *entry=out;
  bb_gb_title_from_name(m.leaf,entry->title,sizeof entry->title);
  bb_cart_list_key(entry,path,"GB-LIST-%016llX");
  break;
 }
 }
 return 1;
}

/* Keep existing loose shortcut identities. The archive search also polls Back
 * between inflate calls, like the NES shortcut search. */
bool bb_forwarder_cart_gb(const char *path,bb_content_id *id,const bb_forwarder_poll *poll)
{
 int result=bb_gb_archive(path,GB_ZIP_SAMPLE,id,NULL,0,poll?poll->poll:NULL,poll?poll->ctx:NULL);
 return result<0?bb_gb_identify(path,NULL,id,NULL,0):result!=0;
}
#endif

#if !defined(BB_USE_FOLDERS_MODULE) || !BB_NEW_GAME_FOLDERS
/* Game Boy cartridge identity. GPL-2.0-or-later. */
#include "gb_cart.h"
#include "core/libgambatte/src/mem/cart_support.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include "cold_code.h"

/* A Game Boy file: all of it goes to the layout's gaps (docs/dev/loadable-core.md). */
#ifndef BB_RESIDENT_MODULE_BUILD
#ifdef __3DS__
#include <zlib.h>
#else
#include "core_blob.h"
#endif
BB_MENU_OBJECT;
#endif

/* The device already links zlib. The standalone ARM host fixtures use the
 * blob reader's portable implementation of the same incremental CRC-32. */
uint32_t bb_gb_crc32(uint32_t crc, const void *data, size_t bytes)
{
#ifdef BB_RESIDENT_MODULE_BUILD
 return bytes ? (uint32_t)crc32(crc, data, (uInt)bytes) : crc;
#elif defined(__3DS__)
 return bytes ? (uint32_t)crc32_z(crc, data, bytes) : crc;
#else
 return bb_core_blob_crc(crc, data, bytes);
#endif
}

enum { ROM_BANK_BYTES = 16 * 1024 };

/* What the launcher lists is what the core loads: its own Sachen detector and type table (cart_support.h, the
 * functions its loader calls), plus the size rules below. Gambatte loads any bank-multiple file, even one with a
 * bad checksum or a cut body; the launcher is stricter on purpose so a damaged dump is reported, not run. */
enum { HEADER_OK, HEADER_UNSUPPORTED, HEADER_TRUNCATED, HEADER_OTHER };

/* listing: false only for whole-bank files within the size limit; the reasons for a refusal look at the header alone. */
static int header_state(const uint8_t *head, size_t length, uint64_t bytes, bool listing)
{
 if(length < BB_GB_HEADER_SIZE ||
    (listing && (bytes < ROM_BANK_BYTES || bytes > BB_GB_ROM_MAX || bytes % ROM_BANK_BYTES)))
  return HEADER_OTHER;

 /* A scrambled Sachen MMC1 header carries no usable checksum, type or size code: the core detects it by its logo. */
 if(length >= 0x1B4 && detectSachenMmc1(head, (unsigned)bytes))
  return HEADER_OK;

 /* The checksum also admits homebrew using its own logo. Gambatte counts
  * complete banks from the file, including non-power-of-two dumps. */
 uint8_t sum = 0;
 for(unsigned i = 0x134; i < 0x14d; ++i)
  sum = (uint8_t)(sum - head[i] - 1);
 if(sum != head[0x14d])
  return HEADER_OTHER;
 if(!cartSupportedType(head[0x147]))
  return HEADER_UNSUPPORTED;

 /* A dump shorter than its header says (a cut file) is damaged, not small. Size codes the table does not know
  * are not checked. */
 uint64_t declared = head[0x148] <= 8 ? (uint64_t)32 * 1024 << head[0x148] :
                     head[0x148] == 0x52 ? 72ull * ROM_BANK_BYTES :
                     head[0x148] == 0x53 ? 80ull * ROM_BANK_BYTES :
                     head[0x148] == 0x54 ? 96ull * ROM_BANK_BYTES : 0;
 return bytes >= declared ? HEADER_OK : HEADER_TRUNCATED;
}

static bool valid_header(const uint8_t *head, size_t length, uint64_t bytes)
{
 return header_state(head, length, bytes, true) == HEADER_OK;
}

/* The cartridge's block as the core lays it out (memptrs.cpp MemPtrs::reset), never less: ROM banks rounded up to a power
 * of two, the RAM banks the header asks for (cartridge.cpp: at most 16), eight work RAM banks (Color; two otherwise),
 * plus the core's own 16 KiB areas around them. */
size_t bb_gb_arena_cartridge_bytes(const unsigned char *head, size_t file_bytes)
{
 size_t banks = 1;
 while(banks * 16 * 1024 < file_bytes)
  banks *= 2;
 static const unsigned char ram_banks[6] = {1, 1, 1, 4, 16, 16};   /* header byte 0x149 */
 size_t ram = head[0x149] < sizeof(ram_banks) ? ram_banks[head[0x149]] : 16;
 return 0x4000 + banks * 0x4000 + 0x4000 + ram * 0x2000 + 8 * 0x1000 + 0x4000;
}

/* Everything else a session allocates, from the allocation inventory (tests/system_conformance/gb_arena.c, measured on the
 * host's 64-bit build, whose pointers and std::string are larger than the device's): see docs/dev/gb-memory.md. */
bool bb_gb_arena_extra_option(const char *word, size_t *bytes)
{
 static const char key[] = "arena_extra=";
 if(!word || strncmp(word, key, sizeof(key) - 1))
  return false;
 const char *v = word + sizeof(key) - 1;
 unsigned long mib = 0;
 if(!*v)
  return false;
 for(; *v; ++v) {
  if(*v < '0' || *v > '9' || mib > 1024)
   return false;
  mib = mib * 10 + (unsigned long)(*v - '0');
 }
 if(mib < 1 || mib > 1024)
  return false;
 *bytes = (size_t)mib << 20;
 return true;
}

size_t bb_gb_arena_bytes_from(const unsigned char *head, size_t file_bytes)
{
 return bb_gb_arena_cartridge_bytes(head, file_bytes) + BB_GB_ARENA_REST + BB_GB_ARENA_MARGIN;
}

#if defined(__3DS__) || (defined(BB_RESIDENT_MODULE_BUILD) && defined(__arm__))
#include "safefile.h"
#define GB_READ_CANCELED() safe_read_cancelled(NULL)
#else
#define GB_READ_CANCELED() false
#endif

/* The same raw header supplies identity, allocation, refusal and palette checks. */
static long raw_header(const char *path,uint8_t head[512],size_t minimum,FILE **keep)
{
 FILE *file=path && !GB_READ_CANCELED()?fopen(path,"rb"):NULL;
 if(!file)return -1;
 long size=GB_READ_CANCELED() || fseek(file,0,SEEK_END)?-1:ftell(file);
 size_t n=size>0 && !GB_READ_CANCELED() && !fseek(file,0,SEEK_SET) && !GB_READ_CANCELED()?
          fread(head,1,512,file):0;
 if(keep)*keep=file;
 else fclose(file);
 return n>=minimum && n==(size<512?(size_t)size:512)?size:-1;
}

bool bb_gb_arena_bytes(const char *path, size_t *bytes)
{
 int result=bb_gb_archive(path,GB_ZIP_ARENA,bytes,NULL,0,NULL,NULL);
 if(result>=0)return result;
 uint8_t head[512];
 long size=raw_header(path,head,BB_GB_HEADER_SIZE,NULL);
 if(size<0 || size>BB_GB_ROM_MAX)return false;
 *bytes = bb_gb_arena_bytes_from(head, (size_t)size);
 return true;
}

/* Why a file that carries a Game Boy header is not run (draft wording, owner to approve); NULL when the reason is
 * not one of these two or the file is not a readable cartridge at all. */
const char *bb_gb_refusal(const char *path)
{
 const char *dot = path ? strrchr(path, '.') : NULL;
 if(!dot || (strcasecmp(dot, ".gb") && strcasecmp(dot, ".gbc")))
  return NULL;
 uint8_t head[512];
 long size=raw_header(path,head,BB_GB_HEADER_SIZE,NULL);
 if(size<0)return NULL;
 int state=header_state(head,size<512?(size_t)size:512,(uint64_t)size,false);
 if(state == HEADER_UNSUPPORTED)
  return "This cartridge uses hardware BreadBox doesn't support yet.";
 return state == HEADER_TRUNCATED ? "This file is shorter than the game says. It may be damaged." : NULL;
}

static bool read_file(void *context, uint64_t offset, uint8_t *out, size_t bytes)
{
 FILE *file = context;
 return !GB_READ_CANCELED() && !fseek(file, (long)offset, SEEK_SET) && !GB_READ_CANCELED() && fread(out, 1, bytes, file) == bytes;
}

static bool read_memory(void *context, uint64_t offset, uint8_t *out, size_t bytes)
{
 memcpy(out, (const uint8_t *)context + offset, bytes);
 return true;
}

/* The save family of a cartridge: a 128-bit digest of every byte the core is given (crc32, byte sum, position-
 * weighted sum and FNV-1a seeded with the length), written out whole as 26 base-32 characters after "GB3-", so
 * two different files never share a battery, clock or state file whatever their listing keys. The digest is
 * streamed: the runner hashes the bytes it holds, Home's Continue lookup hashes the file in chunks. */
void bb_gb_digest_begin(bb_gb_digest *d, size_t size)
{
 *d = (bb_gb_digest){.fnv = 2166136261u ^ (uint32_t)size, .size = size};
}

void bb_gb_digest_add(bb_gb_digest *d, const void *data, size_t bytes)
{
 const uint8_t *p = data;
 d->crc = bb_gb_crc32(d->crc, data, bytes);
 uint32_t sum = d->sum, weighted = d->weighted, fnv = d->fnv, at = d->at;
 for(size_t i = 0; i < bytes; ++i) {
  sum += p[i];
  weighted += ++at * p[i];
  fnv = (fnv ^ p[i]) * 16777619u;
 }
 d->sum = sum, d->weighted = weighted, d->fnv = fnv, d->at = at;
}

bool bb_gb_digest_key(const bb_gb_digest *d, char key[BB_KEY_LEN], uint32_t *crc_out)
{
 if(d->at != d->size || d->size < ROM_BANK_BYTES || d->size > BB_GB_ROM_MAX)
  return false;
 uint8_t digest[17] = {0};   /* 128 bits, then zero bits for the last character */
 const uint32_t words[4] = {d->crc, d->sum, d->weighted, d->fnv};
 for(unsigned i = 0; i < 4; ++i)
  for(unsigned b = 0; b < 4; ++b)
   digest[4 * i + b] = (uint8_t)(words[i] >> (8 * b));
 static const char alphabet[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
 memcpy(key, "GB3-", 4);
 for(unsigned i = 0; i < 26; ++i) {
  unsigned bit = i * 5;
  unsigned word = (unsigned)digest[bit / 8] << 8 | digest[bit / 8 + 1];
  key[4 + i] = alphabet[(word >> (11 - bit % 8)) & 31];
 }
 key[30] = 0;
 if(crc_out)
  *crc_out = d->crc;
 return true;
}

bool bb_gb_storage_key(const void *rom, size_t size, char key[BB_KEY_LEN], uint32_t *crc_out)
{
 if(!rom || size < ROM_BANK_BYTES || size > BB_GB_ROM_MAX)
  return false;
 bb_gb_digest d;
 bb_gb_digest_begin(&d, size);
 bb_gb_digest_add(&d, rom, size);
 return bb_gb_digest_key(&d, key, crc_out);
}

bool bb_gb_storage_key_path(const char *path, char key[BB_KEY_LEN], uint32_t *crc_out, bool (*cancel)(void *), void *arg)
{
 int result=bb_gb_archive(path,GB_ZIP_KEY,key,crc_out,0,cancel,arg);
 if(result>=0)return result;
 FILE *file = fopen(path, "rb");
 if(!file)
  return false;
 long size = fseek(file, 0, SEEK_END) ? -1 : ftell(file);
 enum { CHUNK = 16 * 1024 };
 uint8_t *chunk = malloc(CHUNK);   /* briefly, on Home's Continue worker: no static buffer */
 bb_gb_digest d;
 bool ok = chunk && size >= ROM_BANK_BYTES && size <= BB_GB_ROM_MAX && !fseek(file, 0, SEEK_SET);
 if(ok)
  bb_gb_digest_begin(&d, (size_t)size);
 for(size_t left = ok ? (size_t)size : 0; ok && left;) {
  size_t want = left < CHUNK ? left : CHUNK;
  if((cancel && cancel(arg)) || fread(chunk, 1, want, file) != want)
   ok = false;
  else
   bb_gb_digest_add(&d, chunk, want), left -= want;
 }
 fclose(file);
 free(chunk);
 return ok && bb_gb_digest_key(&d, key, crc_out);
}

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
BB_MENU_CODE void bb_gb_caption_read(const uint8_t *header,bb_gb_caption *caption)
{
 caption->color=(header[0x143]&0x80)!=0;
 unsigned n=0,limit=caption->color?15:16;
 for(unsigned i=0;i<limit && header[0x134+i];++i){
  unsigned char c=header[0x134+i];
  if(c>='a' && c<='z')c-='a'-'A';
  if((c>='A' && c<='Z') || (c>='0' && c<='9'))caption->title[n++]=(char)c;
  else if(n && caption->title[n-1]!='-')caption->title[n++]='-';
 }
 if(n && caption->title[n-1]=='-')n--;
 caption->title[n]=0;
}
#endif

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
typedef bb_gb_caption progress_caption;
#else
typedef void progress_caption;
#endif

static bool read_identity(const char *path, bb_content_id *id, char *error, size_t cap, progress_caption *caption);

bool bb_gb_stamp_read(const char *path, bb_gb_stamp *stamp)
{
 struct stat st;
 if(!path || stat(path, &st))
  return false;
 stamp->size = st.st_size, stamp->mtime = st.st_mtime;
 return true;
}

static struct {
 char path[512], listed[BB_KEY_LEN], key[BB_KEY_LEN];
 bb_gb_stamp stamp;
 uint32_t crc;
} home BB_MENU_BSS;

/* The stamp is the one read BEFORE the bytes were hashed, so a file replaced while it was being read or played
 * never carries the old digest forward. */
void bb_gb_home_remember(const char *path, const bb_gb_stamp *before, const char *listed, const char *key, uint32_t crc)
{
 if(!path || !before || strlen(path) >= sizeof(home.path))
  return;
 memcpy(home.path, path, strlen(path) + 1);
 snprintf(home.listed, sizeof(home.listed), "%s", listed);
 snprintf(home.key, sizeof(home.key), "%s", key);
 home.stamp = *before, home.crc = crc;
}

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
BB_MENU_CODE bool bb_gb_home_keys(const char *path,char key[BB_KEY_LEN],uint32_t *crc,char sampled[BB_KEY_LEN],
 bb_gb_caption *caption,bool (*cancel)(void *),void *arg)
#else
bool bb_gb_home_key(const char *path, char key[BB_KEY_LEN], uint32_t *crc, bool (*cancel)(void *), void *arg)
#endif
{
 bb_gb_stamp stamp;
 bb_content_id listed = {0};
#if !defined(BB_NEW_GAME_FOLDERS) || !BB_NEW_GAME_FOLDERS
 void *caption=NULL;
 char *sampled=NULL;
#endif
 gb_zip_home request={key,crc,sampled};
 int result=bb_gb_archive(path,GB_ZIP_HOME,&request,caption,0,cancel,arg);
 (void)request;
 if(result>=0)return result;
 if(!bb_gb_stamp_read(path, &stamp) || !read_identity(path, &listed, NULL, 0, caption))
  return false;
 if(!home.key[0] || strcmp(home.path, path) || strcmp(home.listed, listed.key) ||
    home.stamp.size != stamp.size || home.stamp.mtime != stamp.mtime) {
  char fresh[BB_KEY_LEN];
  uint32_t fresh_crc;
  if(!bb_gb_storage_key_path(path, fresh, &fresh_crc, cancel, arg))
   return false;
  bb_gb_home_remember(path, &stamp, listed.key, fresh, fresh_crc);
 }
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 if(sampled)memcpy(sampled,listed.key,BB_KEY_LEN);
#endif
 memcpy(key, home.key, BB_KEY_LEN);
 *crc = home.crc;
 return true;
}

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
bool bb_gb_home_key(const char *path,char key[BB_KEY_LEN],uint32_t *crc,bool (*cancel)(void *),void *arg)
{
 return bb_gb_home_keys(path,key,crc,NULL,NULL,cancel,arg);
}
#endif

bool bb_gb_key_from_bytes(const void *rom, size_t size, char key[BB_KEY_LEN])
{
 return rom && size >= ROM_BANK_BYTES && size <= BB_GB_ROM_MAX && fingerprint(read_memory, (void *)rom, size, key);
}

static bool read_identity(const char *path, bb_content_id *id, char *error, size_t cap, progress_caption *caption)
{
 int result=bb_gb_archive(path,GB_ZIP_SAMPLE,id,caption,0,NULL,NULL);
 if(result>0)return true;
 FILE *file=NULL;
 uint8_t header[512];
 long size=result<0?raw_header(path,header,BB_GB_HEADER_SIZE,&file):-1;
 if(result<0 && !file){
  snprintf(error,cap,"Could not open the cartridge.");
  return false;
 }
 if(size<0 || !valid_header(header,size<512?(size_t)size:512,(uint64_t)size)){
  snprintf(error,cap,"Invalid Game Boy cartridge.");
  if(file)fclose(file);
  return false;
 }
 bool ok = fingerprint(read_file, file, (uint64_t)size, id->key);
 fclose(file);
 if(!ok) {
  snprintf(error, cap, "Could not read the complete cartridge.");
  return false;
 }
 /* The full-content CRC is taken by the runner from the bytes it gives the core (gb_retro.c). */
 id->crc = 0;
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 if(caption)bb_gb_caption_read(header,caption);
#else
 (void)caption;
#endif
 return true;
}

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
BB_MENU_CODE bool bb_gb_sample(const char *path,bb_content_id *id,bb_gb_caption *caption)
{
 return read_identity(path,id,NULL,0,caption);
}
#endif

bool bb_gb_accepts(const void *rom, size_t size)
{
 return rom && size >= BB_GB_HEADER_SIZE && valid_header(rom, size < 0x200 ? size : 0x200, size);
}

bool bb_gb_path_is_color(const char *path)
{
 int result=bb_gb_archive(path,GB_ZIP_COLOR,NULL,NULL,0,NULL,NULL);
 if(result>=0)return result;
 uint8_t head[512];
 return raw_header(path,head,0x144,NULL)>=0 && (head[0x143]&0x80);
}

/* A listed game's title is its file name without the extension. */
void bb_gb_title_from_name(const char *name, char *title, size_t cap)
{
 ui_file_title(title, cap, name);
}

void bb_gb_title_from_path(const char *path, char *title, size_t cap)
{
 int result=bb_gb_archive(path,GB_ZIP_TITLE,title,NULL,cap,NULL,NULL);
 if(result>=0)return;
 const char *slash = strrchr(path, '/');
 bb_gb_title_from_name(slash ? slash + 1 : path, title, cap);
}

bb_probe_result bb_gb_probe(const bb_probe_input *in, bb_entry *out)
{
 int result=bb_gb_archive(in->path,GB_ZIP_PROBE,out,NULL,0,NULL,NULL);
 if(result>=0)return result?BB_PROBE_YES:BB_PROBE_NO;
 /* The catalog and play log need distinct keys even for ROMs with identical
  * headers: a few windows of the file, never the whole of it. With a path the
  * file's first 512 bytes decide (a Sachen header lies beyond the registry's
  * 0x150), without one only the header the registry read can. */
 bb_content_id id = {0};
 if(in->path) {
  if(!read_identity(in->path, &id, NULL, 0, NULL))
   return BB_PROBE_NO;
  memcpy(out->key, id.key, sizeof(out->key));
 } else if(!valid_header(in->head, in->head_len, in->size))
  return BB_PROBE_NO;

 bb_gb_title_from_name(in->name, out->title, sizeof(out->title));
 return BB_PROBE_YES;
}

bool bb_gb_identify(const char *path, const bb_entry *entry, bb_content_id *id,
                   char *error, size_t cap)
{
 (void)entry;
 return read_identity(path, id, error, cap, NULL);
}
#endif
