/* GPL-2.0-or-later. The description text table (include/breadbox/bb_text.h). Plain lines "key=text"; blank lines and
 * lines starting with # are skipped. The file is read whole into one block, split in place, and searched by key. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bb_text.h"
#include "cold_code.h"
#ifndef BB_TEXT_FILE
#define BB_TEXT_FILE "romfs:/text/en.txt"   /* the one language for now: the file name is where another language goes */
#endif
typedef struct {const char *key,*text;} text_entry;
static struct {char *block;text_entry *entry;int count,open;} table BB_LATE_BSS;
BB_COLD_SIZE BB_MENU_CODE static void text_load(void)
{
 FILE *f=fopen(BB_TEXT_FILE,"rb");if(!f)return;
 long n=fseek(f,0,SEEK_END)==0?ftell(f):-1;
 char *b=n>0 && n<(1L<<20) && fseek(f,0,SEEK_SET)==0?malloc((size_t)n+1):NULL;
 if(!b || fread(b,1,(size_t)n,f)!=(size_t)n){free(b);fclose(f);return;}
 fclose(f);b[n]=0;
 int lines=1;for(long i=0;i<n;i++)lines+=b[i]=='\n';
 text_entry *e=malloc((size_t)lines*sizeof(*e));if(!e){free(b);return;}
 int c=0;
 for(char *p=b;*p;) {
  char *end=strchr(p,'\n');if(end)*end=0;
  size_t len=strlen(p);if(len && p[len-1]=='\r')p[len-1]=0;
  char *eq=*p!='#'?strchr(p,'='):NULL;
  if(eq && eq>p && eq[1]){*eq=0;e[c++]=(text_entry){p,eq+1};}   /* a key with no text is no entry: the caller's fallback stands */
  if(!end)break;
  p=end+1;
 }
 table.block=b;table.entry=e;table.count=c;
}
BB_COLD_SIZE BB_MENU_CODE bool bb_text_open(void)
{
 if(!table.open++)text_load();
 return table.block!=NULL;
}
BB_COLD_SIZE BB_MENU_CODE void bb_text_close(void)
{
 if(table.open<=0 || --table.open)return;
 free(table.entry);free(table.block);table.entry=NULL;table.block=NULL;table.count=0;
}
BB_MENU_CODE const char *bb_text(const char *key)
{
 for(int i=0;key && i<table.count;i++)if(!strcmp(table.entry[i].key,key))return table.entry[i].text;
 return NULL;
}
/* key.<value's lowercase name>: letters and digits, any other run is one underscore. */
BB_MENU_CODE static size_t value_name(char *name,size_t cap,const char *key,const char *value,const char *tail)
{
 size_t n=(size_t)snprintf(name,cap,"%s.",key?key:"");if(n>=cap)n=cap-1;
 bool gap=true;
 for(const unsigned char *v=(const unsigned char *)(value?value:"");*v && n<cap-1;v++) {
  if((*v>='A' && *v<='Z') || (*v>='a' && *v<='z') || (*v>='0' && *v<='9')){name[n++]=(char)(*v>='A' && *v<='Z'?*v+32:*v);gap=false;}
  else if(!gap){name[n++]='_';gap=true;}
 }
 while(n && name[n-1]=='_')n--;
 name[n]=0;
 if(tail)snprintf(name+n,cap-n,"%s",tail);
 return n;
}
BB_MENU_CODE const char *bb_text_value(const char *key,const char *value)
{
 char name[96];
 value_name(name,sizeof(name),key,value,NULL);
 return value && *value?bb_text(name):NULL;
}
/* The cost class (0 none, 1 minor, 2 major) of key's value on this console: key.<value>.cost_old / .cost_new, else .cost. */
BB_MENU_CODE static int cost_class(const char *key,const char *value,bool new3ds)
{
 char name[112];
 value_name(name,sizeof(name),key,value,new3ds?".cost_new":".cost_old");
 const char *c=bb_text(name);
 if(!c){value_name(name,sizeof(name),key,value,".cost");c=bb_text(name);}
 return c?!strcmp(c,"major")?2:!strcmp(c,"minor")?1:0:0;
}
BB_MENU_CODE int bb_text_cost(const char *key,const char *value,bool new3ds,const char **text)
{
 int cost=value && *value?cost_class(key,value,new3ds):0;
 if(text){
  char name[112];*text=NULL;
  if(cost){value_name(name,sizeof(name),key,value,".cost_text");*text=bb_text(name);if(!*text)*text=bb_text(cost>1?"cost.major":"cost.minor");}
 }
 return cost;
}
BB_MENU_CODE bool bb_text_cost_any(const char *key,bool new3ds)
{
 if(!key || !*key)return false;
 size_t n=strlen(key);
 for(int i=0;i<table.count;i++) {
  const char *k=table.entry[i].key,*dot=strrchr(k,'.');
  if(strncmp(k,key,n) || k[n]!='.' || !dot || dot==k+n)continue;
  if(!strcmp(dot,".cost") || !strcmp(dot,new3ds?".cost_new":".cost_old")) {
   const char *c=table.entry[i].text;
   if(!strcmp(c,"minor") || !strcmp(c,"major"))return true;
  }
 }
 return false;
}
BB_MENU_CODE const char *bb_text_each(const char *key,int *cursor)
{
 if(!key || !*key || !cursor)return NULL;
 size_t n=strlen(key);
 for(;*cursor<table.count;(*cursor)++) {
  const text_entry *e=&table.entry[*cursor];
  if(!strncmp(e->key,key,n) && e->key[n]=='.' && !strchr(e->key+n+1,'.')){(*cursor)++;return e->text;}   /* a value's line; its .cost entries are not lines */
 }
 return NULL;
}
