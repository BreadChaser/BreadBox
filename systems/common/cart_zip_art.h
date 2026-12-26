/* Keep the archive as a fallback even when the member has several aliases. */
#pragma once
#include "boxart.h"
#include <stdio.h>
#if defined(__3DS__) || defined(BB_CART_ZIP_TEST)
#include "cart_zip.h"
#endif
typedef int (*cart_art_lookup)(const char *,const char *,char [][BOXART_NAME],int);
static inline int cart_zip_art(const char *path,const char *code,char out[][BOXART_NAME],int max,
                               bool gb,cart_art_lookup lookup)
{
#if defined(__3DS__) || defined(BB_CART_ZIP_TEST)
 if(max>0 && cart_zip_ext(path,".zip")){
  char member[512],outer[512];
  unz_file_info64 info;
  unzFile z=cart_zip_open(path,gb,member,&info);
  if(!z)return 0;
  unzClose(z);
  int n=lookup(member,code,out,max>1?max-1:max);
  const char *base=strrchr(path,'/');
  base=base?base+1:path;
  const char *ext=strrchr(member,'.');
  int len=snprintf(outer,sizeof outer,"%.*s%s",(int)(strlen(base)-4),base,ext);
  if(n<max && len>0 && (size_t)len<sizeof outer)n+=lookup(outer,code,out+n,max-n);
  /* ZIP paths have no implicit Color database. */
  if(gb && !strcasecmp(ext,".gbc")){
   for(int i=0;i<n;i++)if(out[i][1]!='|'){
    size_t bytes=strlen(out[i]);
    if(bytes+2<BOXART_NAME){memmove(out[i]+2,out[i],bytes+1);memcpy(out[i],"1|",2);}
   }
  }
  return n;
 }
#else
 (void)gb;
#endif
 return lookup(path,code,out,max);
}
