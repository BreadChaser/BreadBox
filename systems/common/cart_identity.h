/* One session entry per reader. Only the copy is locked, never SD I/O.
 * Recheck the member even on FAT where two writes can have the same time. */
#pragma once
#include "cart_identity_wait.h"
#include "cart_zip.h"
#include <stdlib.h>
#include <sys/stat.h>

typedef struct {
 long long size,mtime;
 uint64_t bytes;
 uint32_t crc;
} cart_stamp;

static inline bool cart_stamp_read(const char *path,bool gb,cart_stamp *stamp)
{
 struct stat st;
 if(stat(path,&st))return false;
 unz_file_info64 info={0};
 char name[512];
 unzFile z=cart_zip_open(path,gb,name,&info);
 if(!z)return false;
 bool ok=unzOpenCurrentFile(z)==UNZ_OK && unzCloseCurrentFile(z)==UNZ_OK;
 *stamp=(cart_stamp){st.st_size,st.st_mtime,info.uncompressed_size,info.crc};
 return unzClose(z)==UNZ_OK && ok;
}

static inline bool cart_stamp_same(cart_stamp a,cart_stamp b)
{
 return a.size==b.size && a.mtime==b.mtime && a.bytes==b.bytes && a.crc==b.crc;
}

typedef struct {
 bool busy;
 struct cart_record { cart_stamp stamp; char path[512]; unsigned char value[]; } *record;
} cart_cache;

static inline bool cart_cache_copy(cart_cache *cache,const char *path,cart_stamp stamp,void *value,size_t size,bool store)
{
 if(strlen(path)>=512 || __atomic_test_and_set(&cache->busy,__ATOMIC_ACQUIRE))return false;
 struct cart_record *r=cache->record;
 if(store && !r)cache->record=r=malloc(sizeof *r+size);
 bool hit=r && (store || (!strcmp(path,r->path) && cart_stamp_same(stamp,r->stamp)));
 if(hit && store){
  strcpy(r->path,path);
  r->stamp=stamp;
  memcpy(r->value,value,size);
 }else if(hit)memcpy(value,r->value,size);
 __atomic_clear(&cache->busy,__ATOMIC_RELEASE);
 return hit;
}

static inline bool cart_identity(cart_cache *cache,const char *path,bool gb,void *result,size_t size,
                                 bb_cart_compute compute,void *data,bb_cart_cancel cancel,void *arg)
{
 cart_stamp before,after;
 if(!cart_stamp_read(path,gb,&before))return false;
 if(cart_cache_copy(cache,path,before,result,size,false))return !cancel || !cancel(arg);
 if(!bb_cart_identity_wait(compute,data,cancel,arg) ||
    !cart_stamp_read(path,gb,&after) || !cart_stamp_same(before,after))return false;
 cart_cache_copy(cache,path,before,result,size,true);
 return true;
}
