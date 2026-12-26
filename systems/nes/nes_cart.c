/* Raw and ZIP NES cartridges. GPL-2.0-or-later. */
#include "nes_cart.h"
#ifdef __3DS__
#include "safefile.h"
#endif
#include "nes_header.h"
#include "cold_code.h"
#include "nes_cart_io.h"
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>
#include <zlib.h>

#if !defined(BB_USE_RESIDENT_MODULE)
#ifdef BB_RESIDENT_MODULE_BUILD
#include "resident_module.h"
extern const bb_resident_imports *mod_imports(void);
#define file_io (mod_imports()->room2_cheat_io)
#define malloc(n) mod_imports()->alloc(n)
#define free(p) mod_imports()->dealloc(p)
#define fopen(...) file_io->fopen(__VA_ARGS__)
#define fread(...) file_io->fread(__VA_ARGS__)
#define fclose(...) file_io->fclose(__VA_ARGS__)
#define fseek(...) file_io->fseek(__VA_ARGS__)
#define ftell(...) file_io->ftell(__VA_ARGS__)
#undef ferror
#define ferror(...) file_io->ferror(__VA_ARGS__)
#define snprintf(...) file_io->snprintf(__VA_ARGS__)
#define crc32(...) file_io->crc32(__VA_ARGS__)
#define CART_PROBE mod_nes_cart_probe
#define CART_READ mod_nes_cart_read
#else
#define CART_PROBE local_probe
#define CART_READ local_read
BB_MENU_OBJECT;
#endif
#include "cart_list_key.h"
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#define OWNER_ARG , bb_nes_owner *owner
#define OWNER_PASS , owner
#define OWNER_NONE , NULL
#else
#define OWNER_ARG
#define OWNER_PASS
#define OWNER_NONE
#endif

static bool suffix(const char *name, const char *ext)
{
 size_t n = strlen(name), m = strlen(ext);
 return n >= m && !strcasecmp(name + n - m, ext);
}

static const char *leaf(const char *name)
{
 const char *slash = strrchr(name, '/');
 return slash ? slash + 1 : name;
}

static void title_from_file(const char *name, char *title, size_t cap)
{
 const char *base = leaf(name);
 const char *dot = strrchr(base, '.');
 if(dot && dot > base) snprintf(title, cap, "%.*s", (int)(dot - base), base);
 else snprintf(title, cap, "%s", base);
}

static bool zip_member(const bb_nes_cart_io *io, unzFile zip, unz_file_info64 *info, char *title, size_t cap)
{
 unz_global_info64 all;
 unz64_file_pos pos;
 bool found = false;
 if(io->unzGetGlobalInfo64(zip, &all) != UNZ_OK || !all.number_entry ||
    all.number_entry > 1024 || io->unzGoToFirstFile(zip) != UNZ_OK)
  return false;
 for(ZPOS64_T i = 0; i < all.number_entry; i++) {
  char name[512];
  unz_file_info64 entry;
  if(io->unzGetCurrentFileInfo64(zip, &entry, name, sizeof(name), NULL, 0, NULL, 0) != UNZ_OK ||
     entry.size_filename >= sizeof(name) || memchr(name, 0, entry.size_filename))
   return false;
  name[entry.size_filename] = 0;
  const char *base = leaf(name);
  if(suffix(base, ".nes") && strncmp(name, "__MACOSX/", 9) && strncmp(base, "._", 2)) {
   if(found || (entry.flag & 1) || entry.uncompressed_size < BB_NES_HEADER_BYTES ||
      entry.uncompressed_size > BB_NES_MAX_FILE_BYTES || entry.compressed_size > BB_NES_MAX_FILE_BYTES + 65536u ||
      io->unzGetFilePos64(zip, &pos) != UNZ_OK)
    return false;
   found = true;
   *info = entry;
   if(title && cap)
    title_from_file(base, title, cap);
  }
  if(i + 1 < all.number_entry && io->unzGoToNextFile(zip) != UNZ_OK)
   return false;
 }
 return found && io->unzGoToFilePos64(zip, &pos) == UNZ_OK && io->unzOpenCurrentFile(zip) == UNZ_OK;
}

typedef int (*read_bytes)(const bb_nes_cart_io *, void *, void *, unsigned);

static int read_file(const bb_nes_cart_io *io, void *source, void *buffer, unsigned size)
{
 (void)io;
 FILE *file = source;
 size_t n = fread(buffer, 1, size, file);
 return !n && ferror(file) ? -1 : (int)n;
}

static int read_member(const bb_nes_cart_io *io, void *zip, void *buffer, unsigned size)
{
 return io->unzReadCurrentFile(zip, buffer, size);
}

static bool read_image(const bb_nes_cart_io *io, void *source, read_bytes read, size_t bytes, bb_content_id *id, bb_content_id *legacy,
                       void **rom, size_t *size OWNER_ARG, bool (*cancel)(void *), void *arg)
{
 uint8_t buffer[4096];
 bb_nes_header header;
 if(read(io, source, buffer, BB_NES_HEADER_BYTES) != BB_NES_HEADER_BYTES ||
    !bb_nes_header_read(buffer, BB_NES_HEADER_BYTES, bytes, &header) || !bb_nes_layout_supported(&header)) return false;
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 if(io->import_header) memcpy(io->import_header, buffer, BB_NES_HEADER_BYTES);
#endif
 if(!id && !legacy && !rom) return true;   /* library probe: read only the header */

 uint8_t *data = rom ? malloc(bytes) : NULL;
 if(rom && !data) return false;
 if(data) memcpy(data, buffer, BB_NES_HEADER_BYTES);
 size_t start = BB_NES_HEADER_BYTES + header.trainer_bytes;
 size_t end = start + header.prg_bytes + header.chr_bytes;
 uint32_t whole = crc32(0, buffer, BB_NES_HEADER_BYTES), payload = 0;
 bool ok = true;
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 mbedtls_sha256_context hash;
 io->mbedtls_sha256_init(&hash);
 if(owner)ok=io->mbedtls_sha256_starts_ret(&hash,0)==0;
#endif
 for(size_t at = BB_NES_HEADER_BYTES; ok && at < bytes;) {
  size_t stop = at < start ? start : at < end ? end : bytes;
  unsigned want = stop - at < sizeof(buffer) ? (unsigned)(stop - at) : sizeof(buffer);
  int got = cancel && cancel(arg) ? -1 : read(io, source, buffer, want);
  ok = got > 0 && (unsigned)got <= want;
  if(ok) {
   if(legacy) whole = crc32(whole, buffer, (unsigned)got);
   if(at >= start && at < end) {
    payload = crc32(payload, buffer, (unsigned)got);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
    if(owner)ok=io->mbedtls_sha256_update_ret(&hash,buffer,(size_t)got)==0;
#endif
   }
   if(data) memcpy(data + at, buffer, (size_t)got);
   at += (size_t)got;
  }
 }
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 if(ok && owner){
  memcpy(owner->magic,BB_NES_OWNER_MAGIC,sizeof owner->magic);
  ok=io->mbedtls_sha256_finish_ret(&hash,owner->digest)==0;
  if(ok)owner->crc=crc32(0,owner->digest,sizeof owner->digest);
 }
 io->mbedtls_sha256_free(&hash);
#endif
 if(!ok || read(io, source, buffer, 1) != 0) {
  free(data);
  return false;
 }
 if(id) {
  snprintf(id->key, sizeof(id->key), "NES-CART-%08lX", (unsigned long)payload);
  id->crc = payload;
 }
 if(legacy) {
  snprintf(legacy->key, sizeof(legacy->key), "NES-%08lX", (unsigned long)whole);
  legacy->crc = whole;
 }
 if(rom) { *rom = data; *size = bytes; }
 return true;
}

static bool read_zip(const bb_nes_cart_io *io, const char *path, char *title, size_t cap, bb_content_id *id, bb_content_id *legacy,
                     void **rom, size_t *size OWNER_ARG, bool (*cancel)(void *), void *arg)
{
 unzFile zip = io->unzOpen64(path);
 if(!zip) return false;
 unz_file_info64 info;
 bool ok = zip_member(io, zip, &info, title, cap);
 if(ok) {
  ok = read_image(io, zip, read_member, (size_t)info.uncompressed_size, id, legacy, rom, size OWNER_PASS, cancel, arg);
  if(io->unzCloseCurrentFile(zip) != UNZ_OK) ok = false;
 }
 return io->unzClose(zip) == UNZ_OK && ok;
}

static bool read_raw(const bb_nes_cart_io *io, const char *path, bb_content_id *id, bb_content_id *legacy,
                     void **rom, size_t *size OWNER_ARG, bool (*cancel)(void *), void *arg)
{
 FILE *file = fopen(path, "rb");
 if(!file) return false;
 long length = fseek(file, 0, SEEK_END) ? -1 : ftell(file);
 bool ok = length >= BB_NES_HEADER_BYTES && length <= BB_NES_MAX_FILE_BYTES && !fseek(file, 0, SEEK_SET) &&
           read_image(io, file, read_file, (size_t)length, id, legacy, rom, size OWNER_PASS, cancel, arg);
 return !fclose(file) && ok;
}

bool CART_READ(const bb_nes_cart_io *io, const char *path, bb_content_id *id, bb_content_id *legacy, bb_entry *entry,
                      void **rom, size_t *size OWNER_ARG, bool (*cancel)(void *), void *arg)
{
 if(rom) { *rom = NULL; *size = 0; }
 bool archive = path && suffix(path, ".zip");
 bool ok = path && (archive ? read_zip(io, path, entry ? entry->title : NULL, entry ? sizeof(entry->title) : 0,
                                      id, legacy, rom, size OWNER_PASS, cancel, arg) :
                             read_raw(io, path, id, legacy, rom, size OWNER_PASS, cancel, arg));
 if(ok && entry) {
  if(!archive) title_from_file(path, entry->title, sizeof(entry->title));
  bb_cart_list_key(entry, path, "NES-LIST-%016llX");
 }
 if(!ok && rom) {
  free(*rom);
  *rom = NULL;
  *size = 0;
 }
 return ok;
}

bb_probe_result CART_PROBE(const bb_nes_cart_io *io, const bb_probe_input *in, bb_entry *out)
{
 if(suffix(in->name, ".zip")) {
  if(!in->path || !read_zip(io, in->path, out->title, sizeof(out->title), NULL, NULL, NULL, NULL OWNER_NONE, NULL, NULL))
   return BB_PROBE_NO;
 } else {
  bb_nes_header header;
  if(!bb_nes_header_read(in->head, in->head_len, in->size, &header) || !bb_nes_layout_supported(&header))
   return BB_PROBE_NO;
  title_from_file(in->name, out->title, sizeof(out->title));
 }
 bb_cart_list_key(out, in->path ? in->path : in->name, "NES-LIST-%016llX");
 return BB_PROBE_YES;
}

#endif

#ifndef BB_RESIDENT_MODULE_BUILD
#ifdef BB_USE_RESIDENT_MODULE
#include "resident_module.h"
BB_MENU_OBJECT;
static const bb_nes_cart_api *cart_api(void)
{
 const bb_resident_exports *exp=bb_resident_exports_get();
 return exp?exp->nes_cart:NULL;
}
#define CART_PROBE cart_api()->probe
#define CART_READ cart_api()->read
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#define OWNER_NONE , NULL
#else
#define OWNER_NONE
#endif
#endif
static const bb_nes_cart_io cart_io={
 .unzGetGlobalInfo64=unzGetGlobalInfo64,
 .unzGoToFirstFile=unzGoToFirstFile,
 .unzGetCurrentFileInfo64=unzGetCurrentFileInfo64,
 .unzGetFilePos64=unzGetFilePos64,
 .unzGoToNextFile=unzGoToNextFile,
 .unzGoToFilePos64=unzGoToFilePos64,
 .unzOpenCurrentFile=unzOpenCurrentFile,
 .unzReadCurrentFile=unzReadCurrentFile,
#ifdef __3DS__
 .unzOpen64=safe_zip_open,
#else
 .unzOpen64=unzOpen64,
#endif
 .unzCloseCurrentFile=unzCloseCurrentFile,
 .unzClose=unzClose,
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 .mbedtls_sha256_init=mbedtls_sha256_init,
 .mbedtls_sha256_starts_ret=mbedtls_sha256_starts_ret,
 .mbedtls_sha256_update_ret=mbedtls_sha256_update_ret,
 .mbedtls_sha256_finish_ret=mbedtls_sha256_finish_ret,
 .mbedtls_sha256_free=mbedtls_sha256_free,
#endif
};

bb_probe_result bb_nes_probe(const bb_probe_input *in, bb_entry *out)
{
#ifdef BB_USE_RESIDENT_MODULE
 if(!cart_api())return BB_PROBE_NO;
#endif
 return CART_PROBE(&cart_io,in,out);
}

#include "../common/cart_identity.h"

typedef struct {
 bb_content_id id,legacy;
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 bb_nes_owner owner;
 unsigned char header[BB_NES_HEADER_BYTES];
#endif
} nes_identity;

typedef struct {const char *path; nes_identity *result;} nes_request;

static BB_MENU_CODE bool nes_compute(void *data,bb_cart_cancel cancel,void *arg)
{
 nes_request *request=data;
 nes_identity *r=request->result;
 bb_nes_cart_io io=cart_io;
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 io.import_header=r->header;
 return CART_READ(&io,request->path,&r->id,&r->legacy,NULL,NULL,NULL,&r->owner,cancel,arg);
#else
 return CART_READ(&io,request->path,&r->id,&r->legacy,NULL,NULL,NULL,cancel,arg);
#endif
}

static BB_MENU_CODE bool nes_cached(const char *path,bb_content_id *id,bb_content_id *legacy,
                                    void *owner,unsigned char *header,bb_cart_cancel cancel,void *arg)
{
 static cart_cache cache BB_MENU_BSS;
 nes_identity result;
 nes_request request={path,&result};
 if(!cart_identity(&cache,path,false,&result,sizeof result,nes_compute,&request,cancel,arg))return false;
 if(id)*id=result.id;
 if(legacy)*legacy=result.legacy;
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 if(owner)*(bb_nes_owner *)owner=result.owner;
 if(header)memcpy(header,result.header,sizeof result.header);
#else
 (void)owner;(void)header;
#endif
 return true;
}

bool bb_nes_cart_read(const char *path, bb_content_id *id, bb_content_id *legacy, bb_entry *entry,
                      void **rom, size_t *size, bool (*cancel)(void *), void *arg)
{
#ifdef BB_USE_RESIDENT_MODULE
 if(!cart_api())return false;
#endif
 if(!rom && !entry && (id || legacy) && cart_zip_ext(path,".zip"))
  return nes_cached(path,id,legacy,NULL,NULL,cancel,arg);
 return CART_READ(&cart_io,path,id,legacy,entry,rom,size OWNER_NONE,cancel,arg);
}

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
/* Ask for an ID to drain the member and check its CRC, without loading a ROM. */
BB_MENU_CODE bool bb_nes_import_header(const char *path, unsigned char *header)
{
#ifdef BB_USE_RESIDENT_MODULE
 if(!cart_api())return false;
#endif
 if(cart_zip_ext(path,".zip"))return nes_cached(path,NULL,NULL,NULL,header,NULL,NULL);
 bb_nes_cart_io io = cart_io;
 io.import_header = header;
 bb_content_id id;
 return CART_READ(&io,path,&id,NULL,NULL,NULL,NULL,NULL,NULL,NULL);
}

bool bb_nes_cart_read_owned(const char *path, bb_content_id *id, bb_content_id *legacy, bb_entry *entry,
                            void **rom, size_t *size, bb_nes_owner *owner, bool (*cancel)(void *), void *arg)
{
#ifdef BB_USE_RESIDENT_MODULE
 if(!cart_api())return false;
#endif
 if(!rom && !entry && cart_zip_ext(path,".zip"))
  return nes_cached(path,id,legacy,owner,NULL,cancel,arg);
 return CART_READ(&cart_io,path,id,legacy,entry,rom,size,owner,cancel,arg);
}
#endif

bool bb_nes_identify(const char *path, const bb_entry *entry, bb_content_id *id, char *error, size_t cap)
{
 (void)entry;
#ifdef __3DS__
 if(bb_nes_cart_read(path, id, NULL, NULL, NULL, NULL, safe_read_cancelled, NULL)) return true;
#else
 if(bb_nes_cart_read(path, id, NULL, NULL, NULL, NULL, NULL, NULL)) return true;
#endif
 if(error && cap) snprintf(error, cap, "Invalid iNES cartridge");
 return false;
}

void *bb_nes_read(const bb_launch *launch, size_t *size, bb_content_id *legacy, bb_entry *entry)
{
 bb_content_id id;
 void *data = NULL;
 if(bb_nes_cart_read(launch->path, &id, legacy, entry, &data, size, NULL, NULL) &&
    id.crc == launch->id.crc && !strcmp(id.key, launch->id.key)) return data;
 free(data);
 *size = 0;
 return NULL;
}
#endif
