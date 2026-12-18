#include "app_policy.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <minizip/unzip.h>
#include "cold_code.h"
#include "gba_boxart.h"
#ifndef GBA_BOXART_TABLE
#define GBA_BOXART_TABLE "romfs:/covers/gba-codes.txt"
#endif
#ifdef BB_USE_RESIDENT_MODULE
#include "resident_module.h"
#else
#include "boxart_alias.h"
#define GBA_BOX_ALIAS(i, name, picture) {name, picture},
static const boxart_alias official_aliases[] = {
#include "gba_boxart_aliases.inc"
};
#undef GBA_BOX_ALIAS
#endif

void gba_boxart_stem(const char *path, char *out, size_t len)
{
 const char *base=strrchr(path,'/');base=base?base+1:path;
 snprintf(out,len,"%s",base);char *dot=strrchr(out,'.');if(dot)*dot=0;
}
static int add(char out[][BOXART_NAME],int n,int max,const char *name)
{
 char clean[BOXART_NAME];boxart_sanitize(name,clean,sizeof(clean));
 if(!*clean)return n;
 for(int i=0;i<n;i++)if(!strcmp(out[i],clean))return n;
 if(n<max)snprintf(out[n++],BOXART_NAME,"%s",clean);
 return n;
}

static BB_MENU_CODE int add_known(char out[][BOXART_NAME],int n,int max,const char *name)
{
 char clean[BOXART_NAME];
 boxart_sanitize(name,clean,sizeof(clean));
#ifdef BB_USE_RESIDENT_MODULE
 const char *known=bb_resident_exports_get()->cover_alias->lookup(BB_COVER_ALIAS_GBA, clean);
#else
 const char *known=boxart_alias_find(official_aliases,sizeof(official_aliases)/sizeof(*official_aliases),clean);
#endif
 n=add(out,n,max,clean);
 return known?add(out,n,max,known):n;
}

/* A cartridge code may identify several unrelated games. Use its other
 * names only if the title agrees, or every row names the same game. */
static BB_MENU_CODE int code_candidates(const char *code,char out[][BOXART_NAME],int n,int max)
{
 if(!code || strlen(code)!=4 || n>=max)return n;
 FILE *f=fopen(GBA_BOXART_TABLE,"r");
 if(!f)return n;
 char wanted[2][BOXART_NAME]={0};
 for(int i=0;i<n && i<2;i++)boxart_title_key(out[i],wanted[i],sizeof(wanted[i]));
 char family[BOXART_NAME]={0}, fallback[BOXART_MAX_CANDIDATES][BOXART_NAME];
 char line[BOXART_NAME+8], key[BOXART_NAME];
 int nf=0, initial=n;
 bool ambiguous=false;
 while(fgets(line,sizeof(line),f)){
  int order=strncmp(line,code,4);
  if(order>0)break;
  if(order || line[4]!='\t')continue;
  char *name=line+5;
  name[strcspn(name,"\r\n")]=0;
  boxart_title_key(name,key,sizeof(key));
  if(!*key)continue;
  if(!family[0])strcpy(family,key);
  else ambiguous|=strcmp(family,key)!=0;
  if(!strcmp(key,wanted[0]) || !strcmp(key,wanted[1]))n=add(out,n,max,name);
  else if(!ambiguous)nf=add(fallback,nf,BOXART_MAX_CANDIDATES,name);
  if(n==max)break;
 }
 fclose(f);
 if(!ambiguous && n==initial)
  for(int i=0;i<nf && n<max;i++)n=add(out,n,max,fallback[i]);
 return n;
}

int gba_boxart_candidates(const char *path,const char *code,char out[][BOXART_NAME],int max)
{
 if(!path || max<=0)return 0;
 char stem[BOXART_NAME];gba_boxart_stem(path,stem,sizeof(stem));
 int n=0;
 const char *ext=strrchr(path,'.');
 if(ext && !strcasecmp(ext,".zip")) {
  // Directory metadata only: never extract or checksum a ROM for box art.
  unzFile z=unzOpen64(path);int found=0;char inner[1024],chosen[BOXART_NAME];
  unz_global_info64 gi;
  if(z && unzGetGlobalInfo64(z,&gi)==UNZ_OK && gi.number_entry<=1024 && unzGoToFirstFile(z)==UNZ_OK)do {
   unz_file_info64 fi;
   if(unzGetCurrentFileInfo64(z,&fi,inner,sizeof(inner),NULL,0,NULL,0)!=UNZ_OK || fi.size_filename>=sizeof(inner))break;
   inner[fi.size_filename]=0;const char *e=strrchr(inner,'.'),*b=strrchr(inner,'/');b=b?b+1:inner;
   if(e && !strcasecmp(e,".gba") && strncmp(inner,"__MACOSX/",9) && strncmp(b,"._",2)) {gba_boxart_stem(inner,chosen,sizeof(chosen));found++;}
  }while(unzGoToNextFile(z)==UNZ_OK);
  if(z)unzClose(z);
  if(found==1)n=add_known(out,n,max,chosen);
 }
 n=add_known(out,n,max,stem);
 return code_candidates(code,out,n,max);
}
