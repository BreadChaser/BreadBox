/* Bounded cartridge directory lookup for streaming and cover searches. */
#pragma once
#include <stdbool.h>
#include <string.h>
#include <strings.h>
#include <minizip/unzip.h>
#ifdef __3DS__
#include "safefile.h"
#endif

static inline bool cart_zip_ext(const char *name,const char *ext)
{
 const char *dot=name?strrchr(name,'.'):NULL;
 return dot && !strcasecmp(dot,ext);
}

/* Existing NES and Advance owners always get first refusal. */
static inline unzFile cart_zip_open(const char *path,bool gb,char leaf[512],unz_file_info64 *info)
{
#ifdef __3DS__
 unzFile z=safe_zip_open(path);
#else
 unzFile z=unzOpen64(path);
#endif
 if(!z)return NULL;
 unz_global_info64 all;
 unz64_file_pos pos;
 bool found=false;
 if(unzGetGlobalInfo64(z,&all)!=UNZ_OK || !all.number_entry || all.number_entry>1024 ||
    unzGoToFirstFile(z)!=UNZ_OK)goto fail;
 for(unsigned i=0;i<all.number_entry;i++){
  char name[512];
  unz_file_info64 entry;
  if(unzGetCurrentFileInfo64(z,&entry,name,sizeof name,NULL,0,NULL,0)!=UNZ_OK ||
     entry.size_filename>=sizeof name || memchr(name,0,entry.size_filename))goto fail;
  name[entry.size_filename]=0;
  const char *base=strrchr(name,'/');
  base=base?base+1:name;
  if(strncmp(name,"__MACOSX/",9) && strncmp(base,"._",2)){
   bool nes=cart_zip_ext(base,".nes");
   if(gb && (nes || cart_zip_ext(base,".gba") || cart_zip_ext(base,".agb")))goto fail;
   if(gb?(cart_zip_ext(base,".gb") || cart_zip_ext(base,".gbc")):nes){
    if(found || (entry.flag&1) || unzGetFilePos64(z,&pos)!=UNZ_OK)goto fail;
    found=true;
    *info=entry;
    strcpy(leaf,base);
   }
  }
  if(i+1<all.number_entry && unzGoToNextFile(z)!=UNZ_OK)goto fail;
 }
 if(found && unzGoToFilePos64(z,&pos)==UNZ_OK)return z;
fail:
 unzClose(z);
 return NULL;
}
