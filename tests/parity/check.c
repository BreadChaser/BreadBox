#define _GNU_SOURCE
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include "bb_profile.h"
#include "bb_controls.h"
#include "app_paths.h"
#include "bb_cheats.h"
#include <libretro.h>
static unsigned resets,sets;static char active[1024];
static void reset(void){resets++;sets=0;active[0]=0;}
static void set(unsigned i,bool on,const char *code){assert(i==sets++ && on);snprintf(active,sizeof(active),"%s",code);}
static const char *const sizes[]={"Original","Fit","Stretch"};
static const bb_setting_desc schema[]={
 {.key="screen_size",.kind=BB_SET_CHOICE,.values=sizes,.nvalues=3,.def={1,1}},
 {.key="filter",.kind=BB_SET_TOGGLE}, {.key="audio",.kind=BB_SET_TOGGLE,.def={1,1}}
};

#define CAP (2*1024*1024)
static long alloc_fail_at=-1,alloc_count,live_blocks,live_bytes;
void *__real_malloc(size_t),*__real_calloc(size_t,size_t),*__real_realloc(void *,size_t);void __real_free(void *);
typedef struct {size_t size,pad;} blk;
static int alloc_fails(void){return alloc_fail_at>=0 && alloc_count++==alloc_fail_at;}
static void *counted(void *raw,size_t n){if(!raw)return NULL;((blk *)raw)->size=n;live_blocks++;live_bytes+=(long)n;return (blk *)raw+1;}
void *__wrap_malloc(size_t n){return alloc_fails()?NULL:counted(__real_malloc(n+sizeof(blk)),n);}
void *__wrap_calloc(size_t a,size_t b){return alloc_fails()?NULL:counted(__real_calloc(1,a*b+sizeof(blk)),a*b);}
void __wrap_free(void *p){if(!p)return;blk *h=(blk *)p-1;live_blocks--;live_bytes-=(long)h->size;__real_free(h);}
void *__wrap_realloc(void *p,size_t n){
 if(!p)return __wrap_malloc(n);
 if(alloc_fails())return NULL;
 blk *h=(blk *)p-1;size_t old=h->size;blk *g=__real_realloc(h,n+sizeof(blk));
 if(!g)return NULL;
 live_bytes+=(long)n-(long)old;g->size=n;return g+1;
}
char *__wrap_strdup(const char *s){size_t n=strlen(s)+1;char *p=__wrap_malloc(n);return p?memcpy(p,s,n):NULL;}
static char *slurp_file(const char *path,size_t *n){FILE *f=fopen(path,"rb");assert(f);fseek(f,0,SEEK_END);long l=ftell(f);rewind(f);char *b=malloc((size_t)l+1);assert(fread(b,1,(size_t)l,f)==(size_t)l);b[l]=0;fclose(f);*n=(size_t)l;return b;}
static void put_file(const char *path,const char *b,size_t n){FILE *f=fopen(path,"wb");assert(f && fwrite(b,1,n,f)==n);fclose(f);}
/* a file made piece by piece, with the place and length of each entry's enable value as the test knows it */
typedef struct {char *b;size_t n,cap;unsigned num[6000];size_t at[6000],len[6000];unsigned k;} corpus_t;
static void corpus_reset(corpus_t *c){c->n=c->k=0;}
static void cat(corpus_t *c,const char *s,size_t l){if(c->n+l+1>c->cap){c->cap=(c->n+l+1)*2;c->b=realloc(c->b,c->cap);assert(c->b);}memcpy(c->b+c->n,s,l);c->n+=l;c->b[c->n]=0;}
static void cat_s(corpus_t *c,const char *s){cat(c,s,strlen(s));}
static void enable(corpus_t *c,unsigned num,const char *v,int unused){(void)unused;assert(c->k<6000);c->num[c->k]=num;c->at[c->k]=c->n;c->len[c->k]=strlen(v);c->k++;cat_s(c,v);}
static void entry(corpus_t *c,unsigned num,const char *name,const char *code,const char *en,int unused,const char *eol){
 char t[4096];(void)unused;
 snprintf(t,sizeof(t),"cheat%u_desc = \"%s\"%s",num,name,*eol?eol:"\n");cat_s(c,t);
 snprintf(t,sizeof(t),"cheat%u_code = \"%s\"%s",num,code,*eol?eol:"\n");cat_s(c,t);
 snprintf(t,sizeof(t),"cheat%u_enable = ",num);cat_s(c,t);enable(c,num,en,0);cat_s(c,eol);
}
/* every entry of the file toggled (a few of them when there are thousands): the file changes only inside that entry's enable value,
 * and toggling back makes the original again (identical: whether a value that grew past the cap goes back to its own word aside) */
static void property(const char *what,corpus_t *c,bool identical_back){
 char path[512];bb_cheats k={0};size_t n0,n1,n2;
 bb_cheats_open(&k,"gba","PROP",reset,set,NULL,NULL,0);strcpy(path,k.path);bb_cheats_close(&k);
 put_file(path,c->b,c->n);bb_cheats_open(&k,"gba","PROP",reset,set,NULL,NULL,0);
 assert(bb_cheats_count(&k)==c->k);
 unsigned order[6000];for(unsigned i=0;i<c->k;i++)order[i]=i;
 for(unsigned i=0;i<c->k;i++)for(unsigned j=i+1;j<c->k && c->k<=64;j++)if(c->num[order[j]]<c->num[order[i]]){unsigned t=order[i];order[i]=order[j];order[j]=t;}
 if(c->k>64)for(unsigned i=0;i<c->k;i++)order[i]=i;   /* the big corpus is written in number order */
 unsigned probes[]={0,1,c->k/2,c->k-1};
 for(unsigned p=0;p<4;p++){
  unsigned row=probes[p];bool seen=false;for(unsigned q=0;q<p;q++)seen|=probes[q]==row;if(row>=c->k || seen)continue;
  unsigned e=order[row];size_t at=c->at[e],len=c->len[e];
  char *a=slurp_file(path,&n0);if(n0!=c->n || memcmp(a,c->b,n0)){fprintf(stderr,"%s: file differs before the toggle: %zu vs %zu (first diff at %zu) [%.20s] vs [%.20s]\n",what,n0,c->n,(size_t)({size_t q=0;while(q<n0&&q<c->n&&a[q]==c->b[q])q++;q;}),a+({size_t q=0;while(q<n0&&q<c->n&&a[q]==c->b[q])q++;q;}),c->b+({size_t q=0;while(q<n0&&q<c->n&&a[q]==c->b[q])q++;q;}));abort();}
  bool was=bb_cheats_enabled(&k,row);
  assert(bb_cheats_toggle(&k,row) && bb_cheats_enabled(&k,row)!=was);
  char *b=slurp_file(path,&n1);size_t newlen=n1-(n0-len);
  if(memcmp(a,b,at) || memcmp(a+at+len,b+at+newlen,n0-at-len)){fprintf(stderr,"%s: row %u changed more than its value\n",what,row);abort();}
  assert(newlen!=len || memcmp(a+at,b+at,len));
  assert(bb_cheats_toggle(&k,row) && bb_cheats_enabled(&k,row)==was);
  char *d=slurp_file(path,&n2);
  if(identical_back && (n2!=n0 || memcmp(d,a,n0))){fprintf(stderr,"%s: row %u is not the original after toggling back\n",what,row);abort();}
  free(a);free(b);free(d);
 }
 bb_cheats_close(&k);remove(path);
}
static bool only_plain(const char *code){return code[0]!='9';}
int main(void) {
 char dir[]="parity-test-XXXXXX";assert(mkdtemp(dir));assert(!chdir(dir));
 mkdir("sdmc:",0700);mkdir("sdmc:/3ds",0700);mkdir("sdmc:/3ds/BreadBox",0700);
 bb_profile p;bb_profile_open(&p,"nes","settings",NULL,schema,3,BB_OLD);
 assert(p.value[0]==1 && !p.value[1] && p.value[2]);assert(strstr(bb_profile_source(&p,0),"Built-in"));
 assert(bb_profile_change(&p,0,1));assert(bb_profile_change(&p,1,1));
 bb_profile_open(&p,"nes","settings","NES-ONE",schema,3,BB_NEW);
 assert(p.value[0]==2 && p.value[1]==1 && strstr(bb_profile_source(&p,1),"System defaults"));
 assert(bb_profile_change(&p,0,1));assert(p.value[0]==0 && strstr(bb_profile_source(&p,0),"This game"));
 assert(bb_profile_change(&p,2,1));assert(!p.value[2]);
 bb_profile_open(&p,"nes","settings","NES-TWO",schema,3,BB_OLD);assert(p.value[0]==2 && p.value[2]);
 bb_profile_open(&p,"nes","settings","NES-ONE",schema,3,BB_OLD);assert(!p.value[0] && !p.value[2]);
 assert(bb_profile_clear(&p,0));bb_profile_open(&p,"nes","settings","NES-ONE",schema,3,BB_OLD);assert(p.value[0]==2 && !(p.overrides&1));
 bb_profile_open(&p,"../bad","settings","ONE",schema,3,BB_OLD);assert(!bb_profile_change(&p,0,1));assert(p.value[0]==1);
 uint32_t keys[14];for(unsigned i=0;i<14;i++)keys[i]=1u<<i;
 bb_controls c;bb_controls_open(&c,"gba",NULL,BB_OLD,keys,true);
 uint32_t out[16],a,b;bb_controls_map(&c,out,&a,&b);assert(out[RETRO_DEVICE_ID_JOYPAD_A]==1 && !a && !b);
 for(int i=0;i<11;i++)assert(bb_profile_change(&c.profile,2,1));
 bb_controls_map(&c,out,&a,&b);assert(a==keys[2] && !b);
 bb_controls_open(&c,"gba","ONE",BB_OLD,keys,true);assert(c.profile.value[2]==11);
 assert(bb_profile_change(&c.profile,2,1));bb_controls_map(&c,out,&a,&b);assert(!a && b==keys[2]);
 uint32_t gameplay;assert(bb_controls_actions(&c,keys[2],keys[2],&gameplay)==1 && !gameplay);
 assert(bb_controls_actions(&c,keys[2],0,&gameplay)==0 && !gameplay);
 c.speed_reserved=false;
 assert(bb_profile_change(&c.profile,14,1));assert(bb_profile_change(&c.profile,14,1));
 assert(bb_controls_hotkey(&c,14)==(keys[9]|keys[5]));
 assert(bb_controls_actions(&c,keys[9],keys[9],&gameplay)==0 && gameplay==keys[9]);
 assert(bb_controls_actions(&c,keys[9]|keys[5]|keys[0],keys[5],&gameplay)==1 && gameplay==keys[0]);
 // NES allows Select+R; GBA reserves it for the forthcoming speed controls.
 c.speed_reserved=false;
 // Save/load actions consume their hotkey and resolve duplicate assignments once.
 assert(bb_profile_change(&c.profile,BB_CONTROL_SAVE,1));
 assert(bb_controls_actions(&c,keys[2],keys[2],&gameplay)==2 && !gameplay);
 assert(bb_profile_change(&c.profile,BB_CONTROL_LOAD,1));
 assert(bb_controls_actions(&c,keys[2],keys[2],&gameplay)==0 && !gameplay);
 assert(bb_profile_clear(&c.profile,BB_CONTROL_SAVE));
 assert(bb_controls_actions(&c,keys[2],keys[2],&gameplay)==4 && !gameplay);
 c.speed_reserved=true;
 // GBA FF/rewind own Select+R/L, even when a stale profile picks them.
 c.profile.value[BB_CONTROL_PAUSE]=3;
 assert(!bb_controls_actions(&c,keys[9]|keys[5],keys[5],&gameplay));
 assert(bb_controls_warning(&c,BB_CONTROL_PAUSE));
 assert(bb_controls_change(&c,BB_CONTROL_PAUSE,1));assert(c.profile.value[BB_CONTROL_PAUSE]==5);
 c.profile.value[BB_CONTROL_PAUSE]=4;
 assert(!bb_controls_actions(&c,keys[9]|keys[4],keys[4],&gameplay));
 bb_controls_open(&c,"nes",NULL,BB_OLD,keys,false);assert(!c.profile.value[4] && !c.profile.value[5]);
 assert(bb_profile_clear(&c.profile,4) && !c.profile.value[4]);
 assert(strstr(bb_profile_source(&c.profile,4),"Built-in"));
 char system_path[256];strcpy(system_path,c.profile.system_path);strcpy(c.profile.system_path,"missing/controls.ini");
 assert(!bb_profile_change(&c.profile,0,1) && c.profile.value[0]==1);strcpy(c.profile.system_path,system_path);
 bb_controls_open(&c,"gba","TWO",BB_NEW,keys,true);assert(c.profile.value[2]==11 && c.profile.value[4]==3);
 { /* a cheat file far bigger than any real one (256 MiB hung the start) is set aside unread, never overwritten */
  char hp[256];snprintf(hp,sizeof(hp),APP_SD_ROOT "/cheats/gba/HUGE.cht");
  mkdir("sdmc:",0777);mkdir("sdmc:/3ds",0777);mkdir(APP_SD_ROOT,0777);mkdir(APP_SD_ROOT "/cheats",0777);mkdir(APP_SD_ROOT "/cheats/gba",0777);
  FILE *pf=fopen("/proc/self/io","r");char l[128];size_t before=0,after=0;
  FILE *big=fopen(hp,"w");assert(big);fputs("cheat0_desc = \"x\"\n",big);fclose(big);assert(!truncate(hp,8<<20));
  while(pf && fgets(l,sizeof(l),pf))if(sscanf(l,"rchar: %zu",&before)==1)break;
  if(pf)fclose(pf);
  bb_cheats huge={0};bb_cheats_open(&huge,"gba","HUGE",reset,set,NULL,NULL,0);
  pf=fopen("/proc/self/io","r");while(pf && fgets(l,sizeof(l),pf))if(sscanf(l,"rchar: %zu",&after)==1)break;
  if(pf)fclose(pf);
  struct stat st;assert(bb_cheats_count(&huge)==0 && after-before<64*1024);
  assert(!stat(APP_SD_ROOT "/cheats/gba/HUGE.cht.bad",&st) && st.st_size==8<<20);
  bb_cheats_close(&huge);
 }
 { /* a file that cannot be set aside (every .bad name taken) is never saved over by an add */
  char hp[256];snprintf(hp,sizeof(hp),APP_SD_ROOT "/cheats/gba/LOCKED.cht");
  FILE *big=fopen(hp,"w");assert(big);fputs("cheat0_desc = \"x\"\n",big);fclose(big);assert(!truncate(hp,8<<20));
  for(int n=0;n<100;n++){char bad[300];if(n==0)snprintf(bad,sizeof(bad),"%s.bad",hp);else if(n==1)snprintf(bad,sizeof(bad),"%s.bad2",hp);else snprintf(bad,sizeof(bad),"%s.bad%d",hp,n+1);FILE *t=fopen(bad,"w");assert(t);fputs("taken",t);fclose(t);}
  bb_cheats locked={0};bb_cheats_open(&locked,"gba","LOCKED",reset,set,NULL,NULL,0);
  struct stat ls;assert(!bb_cheats_add(&locked,"Health","32000010 0063"));assert(!stat(hp,&ls) && ls.st_size==8<<20);
  bb_cheats_close(&locked);
 }

 /* A file with more entries than the old list held (20): every entry is listed and a save keeps them all, with their codes whole. */
 {bb_cheats cheats={0};char many[512];bb_cheats_open(&cheats,"gba","MANY",reset,set,NULL,NULL,0);strcpy(many,cheats.path);bb_cheats_close(&cheats);
  static char text[1<<17];
#define SLURP() do{FILE *r_=fopen(many,"r");assert(r_);size_t n_=fread(text,1,sizeof(text)-1,r_);text[n_]=0;fclose(r_);}while(0)
  FILE *f=fopen(many,"w");assert(f);fprintf(f,"cheats = 40\n");
  for(unsigned i=0;i<40;i++)fprintf(f,"cheat%u_desc = \"C%u\"\ncheat%u_code = \"32000010 00%02u\"\ncheat%u_enable = %s\n",i,i,i,i,i,i==39?"true":"false");
  fclose(f);
  for(int round=0;round<2;round++){
   bb_cheats_open(&cheats,"gba","MANY",reset,set,NULL,NULL,0);assert(bb_cheats_count(&cheats)==40);
   for(int t=0;t<3;t++){
    assert(bb_cheats_toggle(&cheats,0));SLURP();
    assert(strstr(text,"cheats = 40\n"));assert(strstr(text,"cheat39_desc = \"C39\""));
    assert(strstr(text,"cheat39_code = \"32000010 0039\""));assert(strstr(text,"cheat39_enable = true"));
    assert(strstr(text,"cheat20_desc = \"C20\""));assert(!strstr(text,"cheat40_"));
   }
   bb_cheats_close(&cheats);
  }
  /* a gap below 20: every entry with a code stays, one after the other */
  f=fopen(many,"w");assert(f);fprintf(f,"cheats = 25\n");
  for(unsigned i=0;i<25;i++){if(i>=5&&i<20)continue;
   fprintf(f,"cheat%u_desc = \"D%u\"\ncheat%u_code = \"%s\"\ncheat%u_enable = false\n",i,i,i,i==3?"":"32000010 0001",i);}
  fclose(f);
  bb_cheats_open(&cheats,"gba","MANY",reset,set,NULL,NULL,0);assert(bb_cheats_count(&cheats)==9);   /* the divider with no code is not a cheat (as before) */
  for(int t=0;t<3;t++){assert(bb_cheats_toggle(&cheats,0));SLURP();
   const unsigned ids[]={0,1,2,4,20,21,22,23,24};
   for(unsigned k=0;k<9;k++){char key[64];snprintf(key,sizeof(key),"_desc = \"D%u\"",ids[k]);assert(strstr(text,key));}
   assert(strstr(text,"cheats = 25\n") && strstr(text,"cheat3_desc = \"D3\"\ncheat3_code = \"\"\n"));}   /* the divider stays, and every number */
  assert(bb_cheats_add(&cheats,"New","32000010 0002"));SLURP();assert(strstr(text,"_desc = \"D24\"") && strstr(text,"_desc = \"New\""));
  bb_cheats_close(&cheats);
  /* a 4 KB code line is kept whole, and the line after it stays its own line */
  f=fopen(many,"w");assert(f);fprintf(f,"cheats = 2\ncheat0_desc = \"A\"\ncheat0_code = \"32000010 0001\"\ncheat0_enable = false\ncheat1_desc = \"L\"\ncheat1_code = \"");
  for(int i=0;i<512;i++)fputs("1234567+",f);
  fputs("\"\ncheat1_enable = true\n",f);fclose(f);
  bb_cheats_open(&cheats,"gba","MANY",reset,set,NULL,NULL,0);assert(bb_cheats_toggle(&cheats,0));assert(bb_cheats_toggle(&cheats,0));bb_cheats_close(&cheats);
  SLURP();{char *code=strstr(text,"cheat1_code = \"");assert(code);char *eol=strchr(code,'\n');assert(eol && eol-code==15+4096+1);
   assert(!strncmp(eol+1,"cheat1_enable = true\n",22));}
  /* a file that became unreadable since it was read is never saved over (trunk 7c3cd3145): the toggle reports the failure */
  f=fopen(many,"w");assert(f);fprintf(f,"cheats = 1\ncheat0_desc = \"A\"\ncheat0_code = \"32000010 0001\"\ncheat0_enable = false\n");fclose(f);
  bb_cheats_open(&cheats,"gba","MANY",reset,set,NULL,NULL,0);assert(bb_cheats_count(&cheats)==1);SLURP();char before[4096];strcpy(before,text);
  chmod(many,0);FILE *probe=fopen(many,"r");
  if(probe)fclose(probe);   /* running as root: permissions do not refuse a read, so this case cannot be forced here */
  else{assert(!bb_cheats_toggle(&cheats,0) && !bb_cheats_enabled(&cheats,0));chmod(many,0644);SLURP();assert(!strcmp(text,before));}
  chmod(many,0644);bb_cheats_close(&cheats);
  /* unreadable before it is opened: nothing listed, nothing saved over */
  chmod(many,0);probe=fopen(many,"r");
  if(probe)fclose(probe);
  else{bb_cheats_open(&cheats,"gba","MANY",reset,set,NULL,NULL,0);assert(bb_cheats_count(&cheats)==0 && !bb_cheats_add(&cheats,"X","32000010 0002"));bb_cheats_close(&cheats);chmod(many,0644);SLURP();assert(!strcmp(text,before));}
  chmod(many,0644);
  /* the file grew past the cheat file cap after it was opened: a save reads none of it and rewrites nothing (trunk 44615d227) */
  f=fopen(many,"w");assert(f);fprintf(f,"cheats = 21\ncheat0_desc = \"A\"\ncheat0_code = \"32000010 0001\"\ncheat0_enable = false\n");fclose(f);
  bb_cheats_open(&cheats,"gba","MANY",reset,set,NULL,NULL,0);assert(bb_cheats_count(&cheats)==1);
  f=fopen(many,"a");assert(f);fprintf(f,"cheat20_desc = \"Z\"\ncheat20_code = \"");
  for(int i=0;i<300000;i++)fputs("1234567+",f);
  fputs("\"\n",f);fclose(f);
  struct stat grown;assert(!stat(many,&grown));
  assert(!bb_cheats_toggle(&cheats,0));
  struct stat after;assert(!stat(many,&after) && after.st_size==grown.st_size && after.st_mtime==grown.st_mtime);
  bb_cheats_close(&cheats);
  /* a read error is not the end of the file (a folder opens for reading and fails when read) */
  {FILE *d=fopen(".","r");if(d){char *l=NULL;size_t r=0;assert(bb_read_line(d,&l,&r,65536)==-2);free(l);fclose(d);}}
#undef SLURP
  remove(many);}
 bb_cheats cheats={0};bb_cheats_open(&cheats,"gba","ONE",reset,set,NULL,NULL,0);
 assert(bb_cheats_add(&cheats,"Health","32000010 0063"));assert(!sets);
 assert(bb_cheats_toggle(&cheats,0));assert(sets==1 && !strcmp(active,"32000010 0063"));
 assert(!bb_cheats_add(&cheats,"Bad\nname","abc"));assert(!bb_cheats_add(&cheats,"Bad","a\"b"));
 bb_cheats_close(&cheats);bb_cheats_open(&cheats,"gba","ONE",reset,set,NULL,NULL,0);assert(bb_cheats_count(&cheats)==1 && bb_cheats_enabled(&cheats,0) && sets==1);
 assert(bb_cheats_toggle(&cheats,0));assert(!sets);
 char *saved_path=cheats.path;cheats.path=strdup("missing/cheats.cht");
 assert(!bb_cheats_toggle(&cheats,0) && !bb_cheats_enabled(&cheats,0) && !sets);free(cheats.path);cheats.path=saved_path;
 bb_cheats_close(&cheats);
 bb_cheats_open(&cheats,"gba","ONE",reset,set,NULL,NULL,0);assert(!bb_cheats_enabled(&cheats,0) && !sets);bb_cheats_close(&cheats);
 bb_cheats_open(&cheats,"nes","ONE",reset,set,NULL,NULL,0);assert(!bb_cheats_count(&cheats));assert(bb_cheats_add(&cheats,"Lives","0010:09"));bb_cheats_close(&cheats);
 bb_cheats_open(&cheats,"gba","ONE",reset,set,NULL,NULL,0);assert(bb_cheats_count(&cheats)==1);
 for(unsigned i=1;i<700;i++)assert(bb_cheats_add(&cheats,"More","32000010 0063"));   /* no fixed limit on the player's own list */
 assert(bb_cheats_count(&cheats)==700 && !bb_cheats_add(&cheats,"Bad","a\"b"));bb_cheats_close(&cheats);
 /* a code the system refuses never shows On: not added, not switched on, and one in the file loads off */
 {
  bb_cheats_open_with(&cheats,"gba","VAL",reset,set,NULL,NULL,0,only_plain);
  assert(!bb_cheats_add(&cheats,"Seed","9A1A83CE 0062") && cheats.refused && !strcmp(cheats.refused,BB_CHEATS_REFUSED_CODE) && !bb_cheats_count(&cheats));
  assert(bb_cheats_add(&cheats,"Fine","32000010 0063"));
  bb_cheats_close(&cheats);
  FILE *f=fopen("sdmc:/3ds/BreadBox/cheats/gba/VAL.cht","w");assert(f);
  fputs("cheats = 2\ncheat0_desc = \"Seed\"\ncheat0_code = \"9A1A83CE 0062\"\ncheat0_enable = true\ncheat1_desc = \"Fine\"\ncheat1_code = \"32000010 0063\"\ncheat1_enable = true\n",f);fclose(f);
  sets=0;bb_cheats_open_with(&cheats,"gba","VAL",reset,set,NULL,NULL,0,only_plain);
  assert(bb_cheats_count(&cheats)==2 && !bb_cheats_enabled(&cheats,0) && bb_cheats_enabled(&cheats,1) && sets==1);   /* the refused one loads off */
  assert(!bb_cheats_toggle(&cheats,0) && !bb_cheats_enabled(&cheats,0) && cheats.refused && !strcmp(bb_cheats_refusal(&cheats),BB_CHEATS_REFUSED_CODE));
  bb_cheats_close(&cheats);
 }

 /* ---- the player's file is edited in place: only the bytes a change concerns change ---- */
 {static corpus_t k;
  /* a file with a BOM, CRLF, comments, an unknown field, entries out of order, no newline at the end */
  corpus_reset(&k);cat_s(&k,"\xEF\xBB\xBF" "cheats = 3\r\n# top comment\r\n");
  entry(&k,2,"Two","32000010 0002","1",0,"\r\n");cat_s(&k,"cheat0_handler = \"1\"\r\n");
  entry(&k,0,"Zero","32000010 0000","true",0,"\r\n");cat_s(&k,"\r\n# between\r\n");
  entry(&k,1,"One","32000010 0001","false",0,"");
  property("bom crlf no final newline",&k,true);
  /* mixed line endings, quoted and compact values, tabs */
  corpus_reset(&k);cat_s(&k,"cheats = 4\n");
  entry(&k,0,"A","32000010 0001","true",0,"\r\n");entry(&k,1,"B","32000010 0002","false",0,"\n");
  cat_s(&k,"cheat2_desc=\"C\"\ncheat2_code=\"32000010 0003\"\ncheat2_enable=");enable(&k,2,"1",0);cat_s(&k,"\r\n");
  cat_s(&k,"\tcheat3_desc\t=\t\"D\"\n\tcheat3_code = \"32000010 0004\"\n\tcheat3_enable = \"");enable(&k,3,"true",0);cat_s(&k,"\"\n");
  property("mixed endings, compact, quoted",&k,true);
  /* duplicates: the last line of a key counts */
  corpus_reset(&k);cat_s(&k,"cheats = 2\ncheat0_desc = \"DupFirst\"\ncheat0_enable = false\ncheat0_code = \"32000010 0009\"\n");
  entry(&k,0,"First","32000010 0001","true",0,"\n");entry(&k,1,"Other","32000010 0002","false",0,"\n");
  property("duplicate keys",&k,true);
  /* a line of 70 KiB, a code line too long to be a cheat */
  corpus_reset(&k);cat_s(&k,"cheats = 2\n# ");for(int i=0;i<70000;i++)cat_s(&k,"x");cat_s(&k,"\n");
  entry(&k,0,"A","32000010 0001","true",0,"\n");cat_s(&k,"cheat5_desc = \"Huge\"\ncheat5_code = \"");for(int i=0;i<70000;i++)cat_s(&k,"1");cat_s(&k,"\"\n");
  entry(&k,1,"B","32000010 0002","false",0,"\n");
  property("70 KiB lines",&k,true);
  /* look-alike keys and stray lines are not the entry's */
  corpus_reset(&k);cat_s(&k,"cheats = 2\ncheat0_desc stray note\n");
  entry(&k,0,"Real name","32000010 0001","false",0,"\n");
  cat_s(&k,"cheat0_desc_extra = \"overwrites_desc\"\ncheat0_code2 = \"32000010 0777\"\ncheat0_enable_note = \"true\"\ncheat00_desc = \"zeros\"\ncheat0_ desc = \"x\"\n");
  entry(&k,1,"Two","32000010 0002","true",0,"\n");
  property("look-alike keys",&k,true);
  /* sparse numbers */
  corpus_reset(&k);cat_s(&k,"cheats = 2\n");entry(&k,16383,"Last","32000010 0003","false",0,"\n");entry(&k,0,"First","32000010 0001","true",0,"\n");
  property("sparse numbers",&k,true);
  /* 5,000 entries */
  corpus_reset(&k);cat_s(&k,"cheats = 5000\n");
  for(unsigned i=0;i<5000;i++){char nm[32];snprintf(nm,sizeof(nm),"Cheat %u",i);entry(&k,i,nm,"32000010 0001",i%3?"false":"true",0,"\n");}
  property("5000 entries",&k,true);
  /* a comment after a value is not part of it: it and the quote stay as they were */
  corpus_reset(&k);cat_s(&k,"cheats = 2 # how many\n");
  cat_s(&k,"cheat0_desc = \"A\" # name\ncheat0_code = \"32000010 0001\" ; code\ncheat0_enable = \"");enable(&k,0,"true",0);cat_s(&k,"\" # on or off\n");
  cat_s(&k,"cheat1_desc = \"B\"\ncheat1_code = \"32000010 0002\"\ncheat1_enable = ");enable(&k,1,"false",0);cat_s(&k," # bare\n");
  property("comments after values",&k,true);
  /* the count line says how many numbers are used, after a gap-append and with no or a smaller count */
  {char path[512];bb_cheats c={0};size_t n;char *t;
   bb_cheats_open(&c,"gba","COUNT",reset,set,NULL,NULL,0);strcpy(path,c.path);bb_cheats_close(&c);
   const char *entries="cheat0_desc = \"A\"\ncheat0_code = \"32000010 0001\"\ncheat0_enable = false\ncheat1_desc = \"B\"\ncheat1_code = \"32000010 0002\"\ncheat1_enable = false\ncheat3_desc = \"D\"\ncheat3_code = \"32000010 0004\"\ncheat3_enable = false\n";
   put_file(path,entries,strlen(entries));bb_cheats_open(&c,"gba","COUNT",reset,set,NULL,NULL,0);
   assert(bb_cheats_add(&c,"New","32000010 0009"));t=slurp_file(path,&n);   /* no count line: made at the top, over the gap's number 2 and the key 3 */
   assert(!strncmp(t,"cheats = 4\ncheat0_desc",22) && strstr(t,"cheat2_desc = \"New\""));free(t);bb_cheats_close(&c);
   char smaller[1024];snprintf(smaller,sizeof(smaller),"cheats = 2 # n\n%s",entries);put_file(path,smaller,strlen(smaller));
   bb_cheats_open(&c,"gba","COUNT",reset,set,NULL,NULL,0);assert(bb_cheats_add(&c,"New","32000010 0009"));t=slurp_file(path,&n);
   assert(!strncmp(t,"cheats = 4 # n\n",15));free(t);assert(bb_cheats_add(&c,"Newer","32000010 0008"));t=slurp_file(path,&n);assert(!strncmp(t,"cheats = 5 # n\n",15) && strstr(t,"cheat4_desc = \"Newer\""));free(t);bb_cheats_close(&c);
   snprintf(smaller,sizeof(smaller),"cheats = 9\n%s",entries);put_file(path,smaller,strlen(smaller));
   bb_cheats_open(&c,"gba","COUNT",reset,set,NULL,NULL,0);assert(bb_cheats_add(&c,"New","32000010 0009"));t=slurp_file(path,&n);assert(!strncmp(t,"cheats = 9\n",11));free(t);bb_cheats_close(&c);
   remove(path);
  }
  /* a file changed behind the screen's back, same size and same time, is not written over (no time stamps are trusted) */
  {char path[512];bb_cheats c={0};size_t n;struct stat st;
   bb_cheats_open(&c,"gba","STALE",reset,set,NULL,NULL,0);strcpy(path,c.path);bb_cheats_close(&c);
   const char *a="cheats = 1\ncheat0_desc = \"A\"\ncheat0_code = \"32000010 0001\"\ncheat0_enable = false\n";
   put_file(path,a,strlen(a));bb_cheats_open(&c,"gba","STALE",reset,set,NULL,NULL,0);assert(bb_cheats_count(&c)==1);
   assert(!stat(path,&st));struct timespec old[2]={st.st_atim,st.st_mtim};
   char *b=strdup(a);b[strlen(b)-3]='x';put_file(path,b,strlen(b));assert(!utimensat(AT_FDCWD,path,old,0));free(b);
   assert(!bb_cheats_toggle(&c,0));char *t=slurp_file(path,&n);assert(strstr(t,"enable = fxlse")==NULL && strstr(t,"cheat0_enable = fa"));free(t);
   bb_cheats_close(&c);remove(path);
  }
  /* what a launch does with the list (the core refuses a code that is on): the view is let go of afterwards */
  {char path[512];bb_cheats c={0};
   bb_cheats_open(&c,"gba","SETTLE",reset,set,NULL,NULL,0);strcpy(path,c.path);bb_cheats_close(&c);
   {const char *one="cheats = 1\ncheat0_desc = \"A\"\ncheat0_code = \"32000010 0001\"\ncheat0_enable = true\n";put_file(path,one,strlen(one));}
   bb_cheats_open(&c,"gba","SETTLE",reset,set,NULL,NULL,0);long b0=live_blocks,y0=live_bytes;
   int row=bb_cheats_nth_on(&c,0);assert(row==0 && bb_cheats_toggle(&c,(unsigned)row));bb_cheats_leave(&c);
   assert(live_blocks==b0 && live_bytes==y0);bb_cheats_close(&c);remove(path);
  }
  /* at the cap: one byte under, exactly at it (off needs one more byte: the value shrinks to 0), one over (set aside, never read) */
  for(int d=-1;d<=1;d++){
   corpus_reset(&k);cat_s(&k,"cheats = 1\n");entry(&k,0,"A","32000010 0001","true",0,"\n");
   long pad=CAP+d-(long)k.n;while(pad>0){long l=pad>1000?1000:pad;char row[1001];memset(row,'x',(size_t)l);row[0]='#';row[l-1]='\n';cat(&k,row,(size_t)l);pad-=l;}
   assert((long)k.n==CAP+d);
   if(d<=0)property("at the cap",&k,d<0);
   else{char path[512];bb_cheats c={0};bb_cheats_open(&c,"gba","PROP",reset,set,NULL,NULL,0);strcpy(path,c.path);bb_cheats_close(&c);
    put_file(path,k.b,k.n);bb_cheats_open(&c,"gba","PROP",reset,set,NULL,NULL,0);assert(bb_cheats_count(&c)==0 && !bb_cheats_toggle(&c,0));bb_cheats_close(&c);}
  }
  /* an entry with no enable line gets one after its last line; adding a code appends in the file's own style and raises the count in place */
  {char path[512];bb_cheats c={0};size_t n;char *t;
   bb_cheats_open(&c,"gba","ADDS",reset,set,NULL,NULL,0);strcpy(path,c.path);bb_cheats_close(&c);
   const char *in="\xEF\xBB\xBF" "cheats = 1\r\ncheat0_desc = \"A\"\r\ncheat0_code = \"32000010 0001\"\r\n# end";
   put_file(path,in,strlen(in));bb_cheats_open(&c,"gba","ADDS",reset,set,NULL,NULL,0);
   assert(bb_cheats_toggle(&c,0) && bb_cheats_enabled(&c,0));t=slurp_file(path,&n);
   assert(strstr(t,"cheat0_code = \"32000010 0001\"\r\ncheat0_enable = true\r\n# end") && !memcmp(t,in,3));free(t);
   assert(bb_cheats_add(&c,"New","32000010 0002"));t=slurp_file(path,&n);
   assert(!strncmp(t,"\xEF\xBB\xBF" "cheats = 2\r\n",14) && strstr(t,"# end\r\ncheat1_desc = \"New\"\r\ncheat1_code = \"32000010 0002\"\r\ncheat1_enable = false\r\n"));
   assert(!strchr(strchr(t,'\n')+1,'\0') || !strstr(t,"\"\ncheat") );free(t);   /* no bare LF line ends were made */
   {int bare=0;t=slurp_file(path,&n);for(size_t i=0;i<n;i++)if(t[i]=='\n' && t[i-1]!='\r')bare++;assert(!bare);free(t);}
   bb_cheats_close(&c);
   /* no count line, no file: both are made */
   put_file(path,"cheat0_desc = \"A\"\ncheat0_code = \"32000010 0001\"\ncheat0_enable = false\n",70);
   bb_cheats_open(&c,"gba","ADDS",reset,set,NULL,NULL,0);assert(bb_cheats_add(&c,"B","32000010 0002"));t=slurp_file(path,&n);
   assert(!strncmp(t,"cheats = 2\ncheat0_desc",22) && strstr(t,"cheat1_desc = \"B\""));free(t);bb_cheats_close(&c);
   remove(path);bb_cheats_open(&c,"gba","ADDS",reset,set,NULL,NULL,0);assert(bb_cheats_add(&c,"C","32000010 0003"));t=slurp_file(path,&n);
   assert(!strncmp(t,"cheats = 1\ncheat0_desc = \"C\"\n",29));free(t);bb_cheats_close(&c);remove(path);
   /* a number no key uses, however far along the file is: cheat16383 alone leaves the rest free */
   put_file(path,"cheat16383_desc = \"End\"\n",24);bb_cheats_open(&c,"gba","ADDS",reset,set,NULL,NULL,0);
   assert(bb_cheats_add(&c,"D","32000010 0004"));t=slurp_file(path,&n);assert(strstr(t,"cheat0_desc = \"D\""));free(t);bb_cheats_close(&c);remove(path);
  }
  /* nothing of the file stays in memory while a game runs: opening it and leaving the screen frees every block it made */
  {char path[512];bb_cheats c={0};
   for(int sparse=0;sparse<2;sparse++){
    corpus_reset(&k);cat_s(&k,"cheats = 5000\n");
    if(sparse)entry(&k,16383,"Far","32000010 0001","true",0,"\n");
    else for(unsigned i=0;i<5000;i++){char nm[32];snprintf(nm,sizeof(nm),"Cheat %u",i);entry(&k,i,nm,"32000010 0001",i%3?"false":"true",0,"\n");}
    bb_cheats_open(&c,"gba","HEAP",reset,set,NULL,NULL,0);strcpy(path,c.path);bb_cheats_close(&c);put_file(path,k.b,k.n);
    long b0=live_blocks,y0=live_bytes;
    bb_cheats_open(&c,"gba","HEAP",reset,set,NULL,NULL,0);
    long b1=live_blocks,y1=live_bytes;assert(b1-b0<=2 && y1-y0<1024);   /* the path, and nothing of the 5,000 entries */
    assert(bb_cheats_count(&c)>0 && live_bytes-y1>(sparse?0:100000));   /* the screen has them */
    bb_cheats_enter(&c);bb_cheats_toggle(&c,0);bb_cheats_leave(&c);
    assert(live_blocks==b1 && live_bytes==y1);
    bb_cheats_close(&c);assert(live_blocks==b0 && live_bytes==y0);
    remove(path);
   }}
  /* out of memory anywhere in a switch or an add: the file is the old one or the new one, never a mixture, nothing leaks */
  {char path[512];bb_cheats c={0};size_t n,n0;char *before,*t;
   bb_cheats_open(&c,"gba","OOM",reset,set,NULL,NULL,0);strcpy(path,c.path);bb_cheats_close(&c);
   const char *in="cheats = 2\ncheat0_desc = \"A\"\ncheat0_code = \"32000010 0001\"\ncheat0_enable = false\ncheat1_desc = \"B\"\ncheat1_code = \"32000010 0002\"\ncheat1_enable = true\n";
   long b0=live_blocks;
   for(long f=0;f<80;f++){
    put_file(path,in,strlen(in));before=slurp_file(path,&n0);
    alloc_fail_at=f;alloc_count=0;
    bb_cheats_open(&c,"gba","OOM",reset,set,NULL,NULL,0);
    bool a=bb_cheats_toggle(&c,0),b=bb_cheats_add(&c,"N","32000010 0003");
    alloc_fail_at=-1;t=slurp_file(path,&n);
    assert((a || !strstr(t,"cheat0_enable = true")) && (b || !strstr(t,"cheat2_")));   /* a refusal changed nothing */
    assert(!strstr(t,"cheat0_enable = false") || !a);
    bb_cheats_close(&c);free(t);free(before);
    assert(live_blocks==b0);
   }
   remove(path);}
 }
 puts("Shared profiles: scope, sources, clear, validation; controls: remap, turbo, hotkey consumption; cheats: persistence, isolation, limits PASS");
}
