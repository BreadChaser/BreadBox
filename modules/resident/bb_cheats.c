#define _POSIX_C_SOURCE 200809L
#ifdef BB_RESIDENT_MODULE_BUILD
#define bb_cheat_fold mod_bb_cheat_fold
#define bb_cheat_hash mod_bb_cheat_hash
#define bb_cheat_file_open mod_bb_cheat_file_open
#define bb_cheat_file_rows mod_bb_cheat_file_rows
#define bb_cheat_file_code mod_bb_cheat_file_code
#define bb_cheat_file_enable mod_bb_cheat_file_enable
#define bb_cheatdb_close mod_bb_cheatdb_close
#define bb_cheatdb_entries mod_bb_cheatdb_entries
#define bb_cheatdb_find mod_bb_cheatdb_find
#define bb_cheatdb_find_extended mod_bb_cheatdb_find_extended
#define bb_cheatdb_find_checked mod_bb_cheatdb_find_checked
#define bb_cheatdb_open mod_bb_cheatdb_open
#define bb_cheatdb_open_list mod_bb_cheatdb_open_list
#define bb_cheatdb_open_next mod_bb_cheatdb_open_next
#define bb_cheatdb_record mod_bb_cheatdb_record
#define bb_cheatdb_set_packs mod_bb_cheatdb_set_packs
#define bb_cheatdb_type_note mod_bb_cheatdb_type_note
#define bb_cheatdb_verify mod_bb_cheatdb_verify
#define bb_cheatlist_close mod_bb_cheatlist_close
#define bb_cheatlist_code mod_bb_cheatlist_code
#define bb_cheatlist_count mod_bb_cheatlist_count
#define bb_cheatlist_each mod_bb_cheatlist_each
#define bb_cheatlist_open mod_bb_cheatlist_open
#define bb_cheatlist_row mod_bb_cheatlist_row
#define bb_cheats_add mod_bb_cheats_add
#define bb_cheats_apply mod_bb_cheats_apply
#define bb_cheats_close mod_bb_cheats_close
#define bb_cheats_count mod_bb_cheats_count
#define bb_cheats_enabled mod_bb_cheats_enabled
#define bb_cheats_enter mod_bb_cheats_enter
#define bb_cheats_force_off mod_bb_cheats_force_off
#define bb_cheats_label mod_bb_cheats_label
#define bb_cheats_leave mod_bb_cheats_leave
#define bb_cheats_note mod_bb_cheats_note
#define bb_cheats_nth_on mod_bb_cheats_nth_on
#define bb_cheats_open mod_bb_cheats_open
#define bb_cheats_open_attached mod_bb_cheats_open_attached
#define bb_cheats_open_checked mod_bb_cheats_open_checked
#define bb_cheats_open_game mod_bb_cheats_open_game
#define bb_cheats_open_slot mod_bb_cheats_open_slot
#define bb_cheats_open_with mod_bb_cheats_open_with
#define bb_cheats_refusal mod_bb_cheats_refusal
#define bb_cheats_toggle mod_bb_cheats_toggle
#endif
#include "app_policy.h"
#include "bb_cheats.h"
#include "bb_cheatdb.h"
#include "cold_code.h"
#define BB_CHEATS_FILE_MAX (2*1024*1024)   /* a bigger file is set aside as .bad (never read, never overwritten) */
BB_MENU_OBJECT;   /* all menu code, in small functions: the linker places each in a gap (one over 255 bytes would take a gap the layout checks need) */
#include "safefile.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include "bb_paths.h"

#ifdef BB_RESIDENT_MODULE_BUILD
#include "resident_module.h"
extern const bb_resident_imports *mod_imports(void);
extern void *mod_malloc(size_t size);
extern void *mod_calloc(size_t n, size_t size);
extern void *mod_realloc(void *p, size_t size);
extern void mod_free(void *p);
#define PROBE_MENU_CODE
#define PROBE_MENU_CONST
#define PROBE_LATE_BSS
#undef errno
#define errno (*mod_imports()->room2_cheat_io->error())
#undef fopen
#define fopen(...) mod_imports()->room2_cheat_io->fopen(__VA_ARGS__)
#undef fread
#define fread(...) mod_imports()->room2_cheat_io->fread(__VA_ARGS__)
#undef fseek
#define fseek(...) mod_imports()->room2_cheat_io->fseek(__VA_ARGS__)
#undef ftell
#define ftell(...) mod_imports()->room2_cheat_io->ftell(__VA_ARGS__)
#undef fclose
#define fclose(...) mod_imports()->room2_cheat_io->fclose(__VA_ARGS__)
#undef fgetc
#define fgetc(...) mod_imports()->room2_cheat_io->fgetc(__VA_ARGS__)
#undef fgets
#define fgets(...) mod_imports()->room2_cheat_io->fgets(__VA_ARGS__)
#undef feof
#define feof(...) mod_imports()->room2_cheat_io->feof(__VA_ARGS__)
#undef ferror
#define ferror(...) mod_imports()->room2_cheat_io->ferror(__VA_ARGS__)
#undef fileno
#define fileno(...) mod_imports()->room2_cheat_io->fileno(__VA_ARGS__)
#undef fstat
#define fstat(...) mod_imports()->room2_cheat_io->fstat(__VA_ARGS__)
#undef fprintf
#define fprintf(...) mod_imports()->room2_cheat_io->fprintf(__VA_ARGS__)
#undef fputs
#define fputs(...) mod_imports()->room2_cheat_io->fputs(__VA_ARGS__)
#undef fwrite
#define fwrite(...) mod_imports()->room2_cheat_io->fwrite(__VA_ARGS__)
#undef mkdir
#define mkdir(...) mod_imports()->room2_cheat_io->mkdir(__VA_ARGS__)
#undef strdup
#define strdup(...) mod_imports()->room2_cheat_io->strdup(__VA_ARGS__)
#undef remove
#define remove(...) mod_imports()->room2_cheat_io->remove(__VA_ARGS__)
#undef strncpy
#define strncpy(...) mod_imports()->room2_cheat_io->strncpy(__VA_ARGS__)
#undef strpbrk
#define strpbrk(...) mod_imports()->room2_cheat_io->strpbrk(__VA_ARGS__)
#undef bsearch
#define bsearch(...) mod_imports()->room2_cheat_io->bsearch(__VA_ARGS__)
#undef qsort
#define qsort(...) mod_imports()->room2_cheat_io->qsort(__VA_ARGS__)
#undef snprintf
#define snprintf(...) mod_imports()->room2_cheat_io->snprintf(__VA_ARGS__)
#undef sscanf
#define sscanf(...) mod_imports()->room2_cheat_io->sscanf(__VA_ARGS__)
#undef crc32
#define crc32(...) mod_imports()->room2_cheat_io->crc32(__VA_ARGS__)
#undef uncompress
#define uncompress(...) mod_imports()->room2_cheat_io->uncompress(__VA_ARGS__)
#undef bbp_make_folders
#define bbp_make_folders(...) mod_imports()->room2_cheat_io->bbp_make_folders(__VA_ARGS__)
#undef bbp_path
#define bbp_path(...) mod_imports()->room2_cheat_io->bbp_path(__VA_ARGS__)
#undef bbp_playthrough_path
#define bbp_playthrough_path(...) mod_imports()->room2_cheat_io->bbp_playthrough_path(__VA_ARGS__)
#undef safe_begin
#define safe_begin(...) mod_imports()->room2_cheat_io->safe_begin(__VA_ARGS__)
#undef safe_finish
#define safe_finish(...) mod_imports()->room2_cheat_io->safe_finish(__VA_ARGS__)
#undef safe_recover
#define safe_recover(...) mod_imports()->room2_cheat_io->safe_recover(__VA_ARGS__)
#undef safe_text_open
#define safe_text_open(...) mod_imports()->room2_cheat_io->safe_text_open(__VA_ARGS__)
#undef safe_text_recover_prepare
#define safe_text_recover_prepare(...) mod_imports()->room2_cheat_io->safe_text_recover_prepare(__VA_ARGS__)

#undef toupper
#define toupper(...) mod_imports()->room2_cheat_io->toupper(__VA_ARGS__)
#define malloc mod_malloc
#define calloc mod_calloc
#define realloc mod_realloc
#define free mod_free
#else
#define PROBE_MENU_CODE BB_MENU_CODE
#define PROBE_MENU_CONST BB_MENU_CONST
#define PROBE_LATE_BSS BB_LATE_BSS
#endif
#define NOINL static __attribute__((noinline))
/* The player's file is the text the player may have written by hand (BOM, CRLF, comments, duplicates, any order, any line
 * length). It is never rebuilt from what was understood of it: it is read whole while a cheats screen is open, the list
 * is a view of spans into those bytes, and a change is an edit of exactly the bytes it concerns (one entry's enable value,
 * lines appended at the end, the entry count). The engine keeps only the codes that are on, in the core. */
enum { USER_INDEX_MAX = 1 << 14, NAME_MAX_BYTES = 1023, CODE_MAX_BYTES = 1 << 16, RING_SLOTS = 16, NONE = -1 };
#define CHL_FULL "No room left for more cheats in this game's file."
typedef struct {uint32_t vs,vl,ls,end;uint16_t num;uint8_t field;} chl_rec;   /* one recognised line: its value, its extent */
typedef struct {uint32_t ns,nl,cs,cl,es,el,first,last;uint16_t num;bool on,has_en,bad;
#ifdef BB_CHEAT_EXTENDED_KEY
 bool layout_refused;
#endif
} chl_ent;   /* one entry (name, code, enable spans) */
typedef struct {uint16_t num;uint32_t row;uint8_t pre;} chl_add;   /* a bundled cheat switched on in this screen: its number, its list row, the line end that was put before it */
 struct bb_cheats_view {
 char *buf;uint32_t len;bool exists,born;   /* the file as it was read (born: there was none) */
 chl_ent *e;unsigned n,cap;                       /* the entries by number */
 unsigned *own;unsigned nown;                     /* the rows of the player's own entries: indices into e */
 uint8_t *used;                                   /* the numbers any cheatN_ key uses */
 uint32_t hs,hl,hcount,hls,hend,bom;bool hfound,crlf,stale;     /* the "cheats =" count line: its value, its lines */
 uint32_t h0count;bool h0found;char h0[16];uint8_t h0len;bool plain;   /* the count line as the file had it when it was read */
 chl_add *add;unsigned nadd,addcap;
 char *ring;unsigned ring_i;                      /* names handed out */
#if BB_PROGRESS_PATHS
 uint64_t *slot_on;unsigned nslot_on,slot_cap;    /* enabled code hashes from Slot N/Cheats on.ini */
 bool slot_file;                                  /* true: Cheats on.ini exists (authoritative, even when empty) */
#endif
};
#if BB_PROGRESS_PATHS
enum { BB_CHEATS_SLOT_CAP = 256 };
static inline char *chl_slot_path(const bb_cheats *c) { return c->path ? c->path + BB_CHEATS_PATH : NULL; }
static inline unsigned char *chl_slot_num(const bb_cheats *c) { return c->path ? (unsigned char *)(c->path + BB_CHEATS_PATH + BB_CHEATS_SLOT_CAP) : NULL; }
static inline bool chl_has_slot(const bb_cheats *c) { return c->path && chl_slot_path(c)[0] != 0; }
static PROBE_MENU_CODE uint64_t chl_span_hash(const char *s,uint32_t len) {
 uint64_t h=14695981039346656037ull;
 for(uint32_t i=0;i<len;i++){
  unsigned char ch=(unsigned char)s[i];
  if(ch!=' '){if(ch>='a'&&ch<='z')ch=(unsigned char)(ch-'a'+'A');h=(h^ch)*1099511628211ull;}
 }
 return h;
}
static PROBE_MENU_CODE bool chl_slot_has(const struct bb_cheats_view *v,uint64_t h) {
 for(unsigned i=0;i<v->nslot_on;i++)if(v->slot_on[i]==h)return true;
 return false;
}
static PROBE_MENU_CODE bool chl_slot_put(struct bb_cheats_view *v,uint64_t h) {
 if(chl_slot_has(v,h))return true;
 if(v->nslot_on==v->slot_cap){
  unsigned cap=v->slot_cap?v->slot_cap*2:16;
  uint64_t *g=realloc(v->slot_on,(size_t)cap*sizeof(*g));
  if(!g)return false;
  v->slot_on=g;v->slot_cap=cap;
 }
 v->slot_on[v->nslot_on++]=h;
 return true;
}
static PROBE_MENU_CODE void chl_slot_drop(struct bb_cheats_view *v,uint64_t h) {
 for(unsigned i=0;i<v->nslot_on;i++)if(v->slot_on[i]==h){v->slot_on[i]=v->slot_on[--v->nslot_on];return;}
}
static PROBE_MENU_CODE bool chl_slot_parse_hex(const char *p,uint64_t *out) {
 uint64_t v=0;unsigned n=0;
 while(*p==' '||*p=='\t')p++;
 for(;n<16;n++,p++){
  unsigned d=*p>='0'&&*p<='9'?(unsigned)(*p-'0'):*p>='a'&&*p<='f'?(unsigned)(*p-'a'+10):*p>='A'&&*p<='F'?(unsigned)(*p-'A'+10):16u;
  if(d==16u)return false;
  v=(v<<4)|d;
 }
 while(*p==' '||*p=='\t'||*p=='\r'||*p=='\n')p++;
 if(*p && *p!='#' && *p!=';')return false;
 *out=v;
 return true;
}
static const char chl_slot_hdr[] PROBE_MENU_CONST = "# BreadBox slot cheat switches\nformat=1\n";
static const char chl_slot_fmt_on[] PROBE_MENU_CONST = "on=%016llx\n";
static const char chl_slot_k_fmt[] PROBE_MENU_CONST = "format=";
static const char chl_slot_k_on[] PROBE_MENU_CONST = "on=";
static PROBE_MENU_CODE bool chl_slot_load(bb_cheats *c) {
 struct bb_cheats_view *v=c->v;
 v->nslot_on=0;v->slot_file=false;
 if(!chl_has_slot(c))return true;
 FILE *f=safe_text_open(chl_slot_path(c),BB_CHEATS_FILE_MAX);
 if(!f)return errno==ENOENT;
 v->slot_file=true;
 char line[128];bool ok=true;
 while(ok && fgets(line,sizeof(line),f)){
  if(!strchr(line,'\n') && !feof(f)){ok=false;break;}
  const char *p=line;while(*p==' '||*p=='\t')p++;
  if(!*p||*p=='\r'||*p=='\n'||*p=='#'||*p==';')continue;
  if(!strncmp(p,chl_slot_k_fmt,7)){
   int fmt=0;char extra=0;
   if(sscanf(p+7,"%d %c",&fmt,&extra)!=1 || fmt!=1)ok=false;
  } else if(!strncmp(p,chl_slot_k_on,3)){
   uint64_t h=0;
   if(!chl_slot_parse_hex(p+3,&h) || !chl_slot_put(v,h))ok=false;
  }
 }
 if(ferror(f))ok=false;
 fclose(f);
 return ok;
}
static PROBE_MENU_CODE bool chl_slot_save(bb_cheats *c) {
 const char *path=chl_slot_path(c);
 char dir[BB_CHEATS_SLOT_CAP];
 snprintf(dir,sizeof(dir),"%s",path);
 char *slash=strrchr(dir,'/');
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 (void)slash;   /* a slot's folder is made only by the slot engine: a deleted slot is never made again here */
#else
 if(slash){*slash=0;if(mkdir(dir,0777) && errno!=EEXIST)return false;}
#endif
 FILE *f=safe_begin(path);
 if(!f)return false;
 bool ok=fputs(chl_slot_hdr,f)>=0;
 for(unsigned i=0;ok && i<c->v->nslot_on;i++)
  ok=fprintf(f,chl_slot_fmt_on,(unsigned long long)c->v->slot_on[i])>0;
 if(ferror(f))ok=false;
 if(!safe_finish(f,path,ok))return false;
 c->v->slot_file=true;
 return true;
}
/* Seed Slot 1's switch list from a hand-dropped Cheats.cht before the first toggle so other enabled entries stay on. */
static PROBE_MENU_CODE bool chl_slot_seed(bb_cheats *c) {
 struct bb_cheats_view *v=c->v;
 if(!chl_has_slot(c) || v->slot_file || *chl_slot_num(c)!=BBP_FIRST_PLAYTHROUGH)return true;
 for(unsigned i=0;i<v->n;i++)
  if(v->e[i].on && !chl_slot_put(v,chl_span_hash(v->buf+v->e[i].cs,v->e[i].cl)))return false;
 return true;
}
#endif
/* ---- reading ---- */
NOINL bool chl_text_ok(const char *s) {return s&&*s&&!strpbrk(s,"\"\r\n");}
NOINL bool chl_id_ok(const char *s) {return s&&*s&&strspn(s,"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_")==strlen(s);}
NOINL bool chl_slurp(const char *path,struct bb_cheats_view *v) {
 FILE *f=safe_text_open(path,BB_CHEATS_FILE_MAX);struct stat st;
 if(!f) {int gone=errno==ENOENT;v->buf=malloc(1);v->born=gone;return gone && v->buf;}   /* any other failure: the file is there and unreadable, nothing may be saved */
 bool ok=!fstat(fileno(f),&st) && S_ISREG(st.st_mode);
 v->buf=ok?malloc((size_t)st.st_size+1):NULL;
 ok=v->buf && fread(v->buf,1,(size_t)st.st_size,f)==(size_t)st.st_size && !ferror(f);
 fclose(f);
 if(ok){v->len=(uint32_t)st.st_size;v->exists=true;}
 return ok;
}
/* the bytes of the file, read again, are the bytes that were read (a stale copy never replaces what someone else wrote; no time stamps) */
NOINL bool chl_same_bytes(FILE *f,const struct bb_cheats_view *v) {
 char chunk[1024];size_t n;uint32_t at=0;
 while((n=fread(chunk,1,sizeof(chunk),f))>0) {
  if(at+n>v->len || memcmp(chunk,v->buf+at,n))return false;
  at+=(uint32_t)n;
 }
 return !ferror(f) && at==v->len;
}
NOINL bool chl_unchanged(const bb_cheats *c) {
 FILE *f=safe_text_open(c->path,BB_CHEATS_FILE_MAX);
 if(!f)return errno==ENOENT && !c->v->exists;
 bool same=c->v->exists && chl_same_bytes(f,c->v);
 fclose(f);
 return same;
}
/* "cheat<N>_" at p (N in canonical form): the text after it */
NOINL const char *chl_num(const char *p,const char *e,unsigned *num) {
 if(e-p<8 || memcmp(p,"cheat",5))return NULL;
 const char *s=p+=5;unsigned n=0;
 while(p<e && *p>='0' && *p<='9' && p-s<6)n=n*10+(unsigned)(*p++-'0');
 if(p==s || p>=e || *p!='_' || n>=USER_INDEX_MAX || (*s=='0' && p-s>1))return NULL;
 *num=n;return p+1;
}
NOINL const char *chl_eq(const char *p,const char *e) {
 while(p<e && (*p==' '||*p=='\t'))p++;
 return p<e && *p=='='?p+1:NULL;
}
/* desc / code / enable followed by "=": the field and the text after "=" */
NOINL int chl_field(const char *p,const char *e,const char **after) {
 static const char *const names[]={"desc","code","enable"
#ifdef BB_CHEAT_EXTENDED_KEY
  ,"bb_cart"
#endif
 };
 for(int k=0;k<(int)(sizeof(names)/sizeof(names[0]));k++) {
  size_t l=strlen(names[k]);
  if((size_t)(e-p)>l && !memcmp(p,names[k],l) && (*after=chl_eq(p+l,e)))return k;
 }
 return NONE;
}
/* what follows a closing quote on its line: nothing, or a comment */
NOINL bool chl_tail_ok(const char *p,const char *e) {
 while(p<e && (*p==' '||*p=='\t'||*p=='\r'))p++;
 return p==e || *p=='#' || *p==';';
}
/* the value: inside its quotes when it has them (the quote that ends the value is the first one that only a comment follows),
 * else the rest of the line, or for a switch or a count the one word; what follows it is not part of it */
NOINL void chl_value(const char *b,const char *p,const char *e,chl_rec *r,bool word) {
 while(p<e && (*p==' '||*p=='\t'))p++;
 const char *s=p,*q=e;
 bool quoted=p<e && *p=='"';
 if(quoted) {
  s=++p;
  for(q=p;q<e && !(*q=='"' && chl_tail_ok(q+1,e));q++){}
 }
 if(!quoted || q==e) {   /* no quotes, or no closing quote */
  if(word)for(q=s;q<e && *q!=' ' && *q!='\t' && *q!='\r' && *q!='#' && *q!=';';q++){}
  else while(q>s && (q[-1]==' '||q[-1]=='\t'||q[-1]=='\r'))q--;
 }
 r->vs=(uint32_t)(s-b);r->vl=(uint32_t)(q-s);
}
typedef struct {chl_rec *r;unsigned n,cap;} chl_recs;
NOINL bool chl_push(chl_recs *rs,const chl_rec *r) {
 if(rs->n==rs->cap) {
  unsigned cap=rs->cap?rs->cap*2:256;
  chl_rec *g=realloc(rs->r,(size_t)cap*sizeof(*g));
  if(!g)return false;
  rs->r=g;rs->cap=cap;
 }
 rs->r[rs->n++]=*r;return true;
}
/* the count line "cheats = N" (the last one counts) */
NOINL void chl_header(struct bb_cheats_view *v,const chl_rec *r) {
 v->hfound=true;v->hs=r->vs;v->hl=r->vl;v->hls=r->ls;v->hend=r->end;v->hcount=0;
 for(uint32_t i=0;i<r->vl && v->buf[r->vs+i]>='0' && v->buf[r->vs+i]<='9' && v->hcount<100000;i++)v->hcount=v->hcount*10+(unsigned)(v->buf[r->vs+i]-'0');
}
/* one line [ls,le) of the file, its text ending at `end` */
NOINL bool chl_line(struct bb_cheats_view *v,chl_recs *rs,uint32_t ls,uint32_t le,uint32_t end) {
 const char *b=v->buf,*p=b+ls,*e=b+le,*q;unsigned num=0;chl_rec r={.ls=ls,.end=end};
 while(p<e && (*p==' '||*p=='\t'))p++;
 if(e-p>=6 && !memcmp(p,"cheats",6) && (q=chl_eq(p+6,e))){chl_value(b,q,e,&r,true);chl_header(v,&r);return true;}
 if(!(q=chl_num(p,e,&num)))return true;
 v->used[num>>3]|=(uint8_t)(1u<<(num&7));
 int f=chl_field(q,e,&q);
 if(f==NONE)return true;
 r.num=(uint16_t)num;r.field=(uint8_t)f;chl_value(b,q,e,&r,f==2);
 return chl_push(rs,&r);
}
NOINL bool chl_lines(struct bb_cheats_view *v,chl_recs *rs) {
 uint32_t pos=v->bom;
 while(pos<v->len) {
  const char *nl=memchr(v->buf+pos,'\n',v->len-pos);
  uint32_t le=nl?(uint32_t)(nl-v->buf):v->len,end=nl?le+1:le;
  if(nl && le>pos && v->buf[le-1]=='\r' && pos==v->bom)v->crlf=true;
  if(!chl_line(v,rs,pos,le,end))return false;
  pos=end;
 }
 return true;
}
NOINL int chl_cmp_rec(const void *a,const void *b) {
 const chl_rec *x=a,*y=b;
 return x->num!=y->num?(x->num<y->num?-1:1):(x->vs<y->vs?-1:x->vs>y->vs);
}
NOINL bool chl_span_ok(const struct bb_cheats_view *v,uint32_t s,uint32_t l,uint32_t max) {
 return l && l<=max && !memchr(v->buf+s,'"',l) && !memchr(v->buf+s,'\r',l) && !memchr(v->buf+s,'\n',l);
}
NOINL bool chl_is_on(const struct bb_cheats_view *v,uint32_t s,uint32_t l) {
 return (l==4 && !memcmp(v->buf+s,"true",4)) || (l==1 && v->buf[s]=='1');
}
/* the entry a group of lines (same number) makes: the last desc, code and enable lines win; a line with no code is not a cheat */
NOINL void chl_make(struct bb_cheats_view *v,const chl_rec *r,unsigned k,chl_ent *e) {
 memset(e,0,sizeof(*e));e->num=r[0].num;e->first=r[0].ls;
 bool name=false,code=false;
 for(unsigned i=0;i<k;i++) {
  if(r[i].ls<e->first)e->first=r[i].ls;
  if(r[i].end>e->last)e->last=r[i].end;
  if(r[i].field==0){e->ns=r[i].vs;e->nl=r[i].vl;name=true;}
  else if(r[i].field==1){e->cs=r[i].vs;e->cl=r[i].vl;code=true;}
#ifdef BB_CHEAT_EXTENDED_KEY
  else if(r[i].field==2)
#else
  else
#endif
   {e->es=r[i].vs;e->el=r[i].vl;e->has_en=true;}
 }
 e->on=e->has_en && chl_is_on(v,e->es,e->el);
 if(!name || !code || !chl_span_ok(v,e->ns,e->nl,NAME_MAX_BYTES) || !chl_span_ok(v,e->cs,e->cl,CODE_MAX_BYTES))e->nl=0;   /* nl 0: not a cheat */
}
NOINL char *chl_dup(const struct bb_cheats_view *v,uint32_t s,uint32_t l) {
 char *t=malloc((size_t)l+1);
 if(t){memcpy(t,v->buf+s,l);t[l]=0;}
 return t;
}
NOINL bool chl_push_ent(struct bb_cheats_view *v,const chl_ent *e) {
 if(v->n==v->cap) {
  unsigned cap=v->cap?v->cap*2:64;
  chl_ent *g=realloc(v->e,(size_t)cap*sizeof(*g));
  if(!g)return false;
  v->e=g;v->cap=cap;
 }
 v->e[v->n++]=*e;return true;
}
/* a code the core refuses loads off */
NOINL bool chl_check(const bb_cheats *c,chl_ent *e) {
 if(!e->on || !c->valid)return true;
 char *code=chl_dup(c->v,e->cs,e->cl);
 if(!code)return false;
 e->bad=!c->valid(code);
 free(code);
 return true;
}
#ifdef BB_CHEAT_EXTENDED_KEY
PROBE_MENU_CODE static void chl_cart_hex(char text[33],const uint8_t key[16])
{
 static const char hex[]="0123456789abcdef";
 for(unsigned i=0;i<16;++i){text[2*i]=hex[key[i]>>4];text[2*i+1]=hex[key[i]&15];}
 text[32]=0;
}
PROBE_MENU_CODE static bool chl_cart_refused(const bb_cheats *c,const chl_rec *r,unsigned count)
{
 if(!c->has_extended_key)return false;
 for(unsigned i=count;i--;) {
  if(r[i].field!=3)continue;
  char expected[33];
  chl_cart_hex(expected,c->db_extended_key);
  return r[i].vl!=32 || memcmp(c->v->buf+r[i].vs,expected,32);
 }
 return false;   /* a player's code has no binding */
}
#endif
NOINL bool chl_fold(bb_cheats *c,chl_rec *r,unsigned n) {
 for(unsigned i=0,k;i<n;i+=k) {
  chl_ent e;
  for(k=1;i+k<n && r[i+k].num==r[i].num;k++){}
  chl_make(c->v,r+i,k,&e);
  if(!e.nl)continue;
#ifdef BB_CHEAT_EXTENDED_KEY
  e.layout_refused=chl_cart_refused(c,r+i,k);
#endif
#if BB_PROGRESS_PATHS
  if(chl_has_slot(c) && (c->v->slot_file || *chl_slot_num(c)!=BBP_FIRST_PLAYTHROUGH))
   e.on=chl_slot_has(c->v,chl_span_hash(c->v->buf+e.cs,e.cl));
#endif
  if(!chl_check(c,&e) || !chl_push_ent(c->v,&e))return false;
 }
 return true;
}
NOINL int chl_find_num(const struct bb_cheats_view *v,unsigned num) {
 unsigned lo=0,hi=v->n;
 while(lo<hi){unsigned m=(lo+hi)/2;if(v->e[m].num<num)lo=m+1;else hi=m;}
 return lo<v->n && v->e[lo].num==num?(int)lo:NONE;
}
NOINL chl_add *chl_add_row(const struct bb_cheats_view *v,unsigned row) {
 for(unsigned i=0;i<v->nadd;i++)if(v->add[i].row==row)return &v->add[i];
 return NULL;
}
NOINL bool chl_is_added(const struct bb_cheats_view *v,unsigned num) {
 for(unsigned i=0;i<v->nadd;i++)if(v->add[i].num==num)return true;
 return false;
}
/* the player's own rows: every entry the bundled switches of this screen did not make */
NOINL bool chl_rows(struct bb_cheats_view *v) {
 free(v->own);v->nown=0;
 v->own=malloc((v->n?v->n:1)*sizeof(*v->own));
 for(unsigned i=0;v->own && i<v->n;i++)if(!chl_is_added(v,v->e[i].num))v->own[v->nown++]=i;
 return v->own!=NULL;
}
NOINL void chl_drop_parsed(struct bb_cheats_view *v) {
 free(v->e);free(v->own);v->e=NULL;v->own=NULL;v->n=v->cap=v->nown=0;
 v->hfound=false;v->hcount=v->hs=v->hl=0;
}
NOINL bool chl_parse(bb_cheats *c) {
 struct bb_cheats_view *v=c->v;chl_recs rs={0};
 chl_drop_parsed(v);memset(v->used,0,USER_INDEX_MAX/8);v->crlf=false;v->stale=true;
 v->bom=v->len>=3 && !memcmp(v->buf,"\xEF\xBB\xBF",3)?3:0;
 bool ok=chl_lines(v,&rs);
 if(ok && rs.n){qsort(rs.r,rs.n,sizeof(*rs.r),chl_cmp_rec);ok=chl_fold(c,rs.r,rs.n);}
 if(ok)ok=chl_rows(v);
 free(rs.r);
 v->stale=!ok;
 return ok;
}
NOINL void chl_view_free(bb_cheats *c) {
 struct bb_cheats_view *v=c->v;
 if(!v)return;
#if BB_PROGRESS_PATHS
 free(v->slot_on);
#endif
 free(v->buf);free(v->e);free(v->own);free(v->used);free(v->add);free(v->ring);free(v);
 c->v=NULL;
}
/* the count line as the file had it, for putting it back */
NOINL void chl_note_count(struct bb_cheats_view *v) {
 v->h0found=v->hfound;v->h0count=v->hcount;
 v->h0len=v->hl<=sizeof(v->h0)?(uint8_t)v->hl:(uint8_t)255;   /* 255: too long to keep, the number is written back */
 if(v->hfound && v->h0len!=255)memcpy(v->h0,v->buf+v->hs,v->h0len);
}
/* the file's view, made when first asked (menus ask while a cheats screen is open; a running game asks for nothing) */
NOINL bool chl_view(bb_cheats *c) {
 if(c->v)return !c->v->stale || chl_parse(c);   /* a file written but not yet read back (memory) is read when asked */
 if(!c->path)return false;
 c->v=calloc(1,sizeof(*c->v));
#if BB_PROGRESS_PATHS
 if(c->v){c->v->used=calloc(USER_INDEX_MAX/8,1);if(!c->v->used || !chl_slurp(c->path,c->v) || !chl_slot_load(c) || !chl_parse(c))chl_view_free(c);else chl_note_count(c->v);}
#else
 if(c->v){c->v->used=calloc(USER_INDEX_MAX/8,1);if(!c->v->used || !chl_slurp(c->path,c->v) || !chl_parse(c))chl_view_free(c);else chl_note_count(c->v);}
#endif
 if(!c->v)c->unavailable=true;
 return c->v!=NULL;
}
/* ---- what is on ---- */
NOINL bool chl_forced(const bb_cheats *c,unsigned num) {
 for(unsigned i=0;i<c->nforced;i++)if(c->forced[i]==num)return true;
 return false;
}
NOINL bool chl_live(const bb_cheats *c,const chl_ent *e) {
#ifdef BB_CHEAT_EXTENDED_KEY
 if(e->layout_refused)return false;
#endif
 return e->on && !e->bad && !chl_forced(c,e->num);
}
NOINL unsigned chl_active(bb_cheats *c) {
 unsigned n=0;
 for(unsigned i=0;i<c->v->n;i++)n+=chl_live(c,&c->v->e[i]);
 return n;
}
/* the longest code that is on (the room one copy needs) */
NOINL uint32_t chl_longest(const bb_cheats *c) {
 uint32_t m=0;
 for(unsigned i=0;i<c->v->n;i++)if(chl_live(c,&c->v->e[i]) && c->v->e[i].cl>m)m=c->v->e[i].cl;
 return m;
}
NOINL void chl_set_one(const bb_cheats *c,unsigned n,const chl_ent *e,char *tmp) {
 memcpy(tmp,c->v->buf+e->cs,e->cl);tmp[e->cl]=0;
 c->set(n,true,tmp);
}
/* The codes applied: the player's entries that are on, then the bundled ones switched on in this screen. */
NOINL bool chl_apply(bb_cheats *c) {
 if(!c->reset||!c->set)return true;
 if(!chl_view(c))return false;   /* no view (out of memory): what is on stays on */
 struct bb_cheats_view *v=c->v;unsigned n=0;
 char *tmp=malloc((size_t)chl_longest(c)+1);
 if(!tmp)return false;
 c->reset();
 for(unsigned i=0;i<v->nown;i++)if(chl_live(c,&v->e[v->own[i]]))chl_set_one(c,n++,&v->e[v->own[i]],tmp);
 for(unsigned i=0;i<v->nadd;i++){int k=chl_find_num(v,v->add[i].num);if(k>=0 && chl_live(c,&v->e[k]))chl_set_one(c,n++,&v->e[k],tmp);}
 free(tmp);
 return true;
}
void bb_cheats_apply(bb_cheats *c) {chl_apply(c);}
int bb_cheats_nth_on(const bb_cheats *c,unsigned n) {
 bb_cheats *m=(bb_cheats *)c;
 if(!chl_view(m))return -1;
 struct bb_cheats_view *v=m->v;
 for(unsigned i=0;i<v->nown;i++)if(chl_live(m,&v->e[v->own[i]]) && !n--)return (int)i;
 for(unsigned i=0;i<v->nadd;i++){int k=chl_find_num(v,v->add[i].num);if(k>=0 && chl_live(m,&v->e[k]) && !n--)return (int)(v->nown+v->add[i].row);}
 return -1;
}
/* ---- opening ---- */
#if BB_PROGRESS_PATHS
/* The running game's switches: with Save Slots, the bound playthrough's (number 0: resolved by the path service). */
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#define CHL_RUNNING_SLOT(game) ((bbp_playthrough){(game),(game) && (game)->progress_dir?0:BBP_FIRST_PLAYTHROUGH,0})
#else
#define CHL_RUNNING_SLOT(game) ((bbp_playthrough){(game),BBP_FIRST_PLAYTHROUGH,(game) && (game)->progress_dir?BBP_INITIAL_GENERATION:0})
#endif
static PROBE_MENU_CODE bool chl_find_slot_path(bb_cheats *c,const bbp_playthrough *slot) {
 const bbp_game *game=slot->game;
 bbp_make_folders(BBP_FOLDER_CHEATS,game,false);
 c->path=calloc(1,BB_CHEATS_PATH+BB_CHEATS_SLOT_CAP+1);   /* shared Cheats.cht + per-slot Cheats on.ini (same heap block) */
 if(!c->path)return false;
 int length=bbp_path(c->path,BB_CHEATS_PATH,BBP_CHEATS,game,0,NULL);
 if(length<0 || length>=BB_CHEATS_PATH){free(c->path);c->path=NULL;return false;}
 safe_recover(c->path);
 /* a file that cannot be read or set aside is never saved over (too big: set aside as .bad, never read) */
 if(safe_text_recover_prepare(c->path,BB_CHEATS_FILE_MAX)==SAFE_TEXT_UNREADABLE){free(c->path);c->path=NULL;return false;}
 if(game->progress_dir){
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
  /* number 0: the playthrough the path service has bound (Save Slots), its number read back from its folder */
  int sl=slot->number?bbp_playthrough_path(chl_slot_path(c),BB_CHEATS_SLOT_CAP,BBP_CHEATS_ON,slot,0,NULL):
   bbp_path(chl_slot_path(c),BB_CHEATS_SLOT_CAP,BBP_CHEATS_ON,game,0,NULL);
  const char *at=sl>(int)sizeof "/Slot 1/Cheats on.ini" && sl<BB_CHEATS_SLOT_CAP?
   chl_slot_path(c)+sl-(int)sizeof "/Slot 1/Cheats on.ini"+1:NULL;   /* ".../Slot N/Cheats on.ini" */
  unsigned number=slot->number?slot->number:at && !strncmp(at,"/Slot ",6) && at[6]>='1' && at[6]<='0'+BBP_PLAYTHROUGH_COUNT?
   (unsigned)(at[6]-'0'):0;
  if(sl<0 || sl>=BB_CHEATS_SLOT_CAP || !number){free(c->path);c->path=NULL;return false;}
  *chl_slot_num(c)=(unsigned char)number;
#else
  int sl=bbp_playthrough_path(chl_slot_path(c),BB_CHEATS_SLOT_CAP,BBP_CHEATS_ON,slot,0,NULL);
  if(sl<0 || sl>=BB_CHEATS_SLOT_CAP){free(c->path);c->path=NULL;return false;}
  *chl_slot_num(c)=(unsigned char)slot->number;
#endif
  safe_recover(chl_slot_path(c));
  if(safe_text_recover_prepare(chl_slot_path(c),BB_CHEATS_FILE_MAX)==SAFE_TEXT_UNREADABLE){free(c->path);c->path=NULL;return false;}
 }
 return true;
}
#else
#ifdef BB_CHEAT_EXTENDED_KEY
NOINL bool chl_find_path(bb_cheats *c,const bbp_game *game) {
#else
NOINL bool chl_find_path(bb_cheats *c,const char *sys,const char *key) {
 const bbp_game *game=BBP_GAME(sys,key);
#endif
 bbp_make_folders(BBP_FOLDER_CHEATS,game,false);
 c->path=malloc(BB_CHEATS_PATH);   /* the file name is part of the session, not a static buffer */
 if(!c->path)return false;
 int length=bbp_path(c->path,BB_CHEATS_PATH,BBP_CHEATS,game,0,NULL);
 if(length<0 || length>=BB_CHEATS_PATH){free(c->path);c->path=NULL;return false;}
 safe_recover(c->path);
 /* a file that cannot be read or set aside is never saved over (too big: set aside as .bad, never read) */
 if(safe_text_recover_prepare(c->path,BB_CHEATS_FILE_MAX)==SAFE_TEXT_UNREADABLE){free(c->path);c->path=NULL;return false;}
 return true;
}
#endif
void bb_cheats_close(bb_cheats *c) {
 if(c->reset)c->reset();
 bb_cheatlist_close(c->list);
 chl_view_free(c);free(c->forced);free(c->path);
 memset(c,0,sizeof(*c));
}
#if BB_PROGRESS_PATHS
PROBE_MENU_CODE void bb_cheats_open_slot(bb_cheats *c,const bbp_playthrough *slot,void (*reset)(void),void (*set)(unsigned,bool,const char *),
 const char *db_path,const uint8_t *db_key,unsigned max_active,bool (*valid)(const char *)) {
 bb_cheats_close(c);c->reset=reset;c->set=set;c->valid=valid;c->max_active=max_active?max_active:~0u;if(reset)reset();
 if(db_path && db_key){c->db_path=db_path;memcpy(c->db_key,db_key,sizeof(c->db_key));c->has_db=true;}
 if(!slot||!slot->game||!chl_id_ok(slot->game->system)||!chl_id_ok(slot->game->key)||!chl_find_slot_path(c,slot))return;
 /* Out of memory reading the player's file: nothing is applied and nothing can be saved over the file. */
 if(!chl_view(c)){free(c->path);c->path=NULL;return;}
 bb_cheats_apply(c);
 chl_view_free(c);   /* a running game keeps only the codes the core holds */
}
PROBE_MENU_CODE void bb_cheats_open_game(bb_cheats *c,const bbp_game *game,void (*reset)(void),void (*set)(unsigned,bool,const char *),
 const char *db_path,const uint8_t *db_key,unsigned max_active,bool (*valid)(const char *)) {
 const bbp_playthrough first=CHL_RUNNING_SLOT(game);
 bb_cheats_open_slot(c,&first,reset,set,db_path,db_key,max_active,valid);
}
#else
void bb_cheats_open_with(bb_cheats *c,const char *sys,const char *key,void (*reset)(void),void (*set)(unsigned,bool,const char *),
 const char *db_path,const uint8_t *db_key,unsigned max_active,bool (*valid)(const char *)) {
 bb_cheats_close(c);c->reset=reset;c->set=set;c->valid=valid;c->max_active=max_active?max_active:~0u;if(reset)reset();
 if(db_path && db_key){c->db_path=db_path;memcpy(c->db_key,db_key,sizeof(c->db_key));c->has_db=true;}
 if(!chl_id_ok(sys)||!chl_id_ok(key))return;
#ifdef BB_CHEAT_EXTENDED_KEY
 if(!chl_find_path(c,BBP_GAME(sys,key)))return;
#else
 if(!chl_find_path(c,sys,key))return;
#endif
 /* Out of memory reading the player's file: nothing is applied and nothing can be saved over the file. */
 if(!chl_view(c)){free(c->path);c->path=NULL;return;}
 bb_cheats_apply(c);
 chl_view_free(c);   /* a running game keeps only the codes the core holds */
}
#endif
#if BB_PROGRESS_PATHS
void bb_cheats_open_with(bb_cheats *c,const char *sys,const char *key,void (*reset)(void),void (*set)(unsigned,bool,const char *),
 const char *db_path,const uint8_t *db_key,unsigned max_active,bool (*valid)(const char *)) {
 bb_cheats_open_game(c,BBP_GAME(sys,key),reset,set,db_path,db_key,max_active,valid);
}
#endif
void bb_cheats_open(bb_cheats *c,const char *sys,const char *key,void (*reset)(void),void (*set)(unsigned,bool,const char *),
 const char *db_path,const uint8_t *db_key,unsigned max_active) {
 bb_cheats_open_with(c,sys,key,reset,set,db_path,db_key,max_active,NULL);
}
#ifdef BB_CHEAT_EXTENDED_KEY
void bb_cheats_open_attached(bb_cheats *c,const bbp_game *game,void (*reset)(void),
 void (*set)(unsigned,bool,const char *),const char *db_path,const uint8_t db_key[16],
 unsigned max_active,bool (*valid)(const char *))
{
 bb_cheats_close(c);
 c->reset=reset;c->set=set;c->valid=valid;c->max_active=max_active;
 c->db_path=db_path;c->db_extended_key=db_key;c->has_db=c->has_extended_key=true;
 if(reset)reset();
 if(!game || !chl_id_ok(game->system) || !chl_id_ok(game->key))return;
#if BB_PROGRESS_PATHS
 const bbp_playthrough first=CHL_RUNNING_SLOT(game);
 if(!chl_find_slot_path(c,&first))return;
#else
 if(!chl_find_path(c,game))return;
#endif
 if(!chl_view(c)){free(c->path);c->path=NULL;return;}
 bb_cheats_apply(c);
 chl_view_free(c);
}
#endif
void bb_cheats_open_checked(bb_cheats *c,const char *sys,const char *key,void (*reset)(void),void (*set)(unsigned,bool,const char *),
 bool (*valid)(const char *)) {
 bb_cheats_open_with(c,sys,key,reset,set,NULL,NULL,0,valid);
}
/* ---- the bundled list, while the cheats screen is open ---- */
NOINL int chl_cmp64(const void *a,const void *b) {
 uint64_t x=*(const uint64_t *)a,y=*(const uint64_t *)b;
 return x<y?-1:x>y;
}
#ifdef BB_CHEAT_EXTENDED_KEY
/* the player's and the bundled codes this cartridge's layout accepts, hashed (menu thread) */
PROBE_MENU_CODE static bool chl_hide_fill(const struct bb_cheats_view *v,uint64_t *h,unsigned *count)
{
 *count=0;
 for(unsigned i=0;i<v->n;i++) {
  if(v->e[i].layout_refused)continue;
  char *code=chl_dup(v,v->e[i].cs,v->e[i].cl);
  if(!code)return false;
  h[(*count)++]=bb_cheat_hash(code);free(code);
 }
 return true;
}
#endif
/* the player's codes, hashed and sorted: the bundled list does not show them again */
NOINL uint64_t *chl_hide(const bb_cheats *c
#ifdef BB_CHEAT_EXTENDED_KEY
 ,unsigned *count
#endif
) {
 const struct bb_cheats_view *v=c->v;
 uint64_t *h=malloc((v->n?v->n:1)*sizeof(*h));
#ifdef BB_CHEAT_EXTENDED_KEY
 if(h && !chl_hide_fill(v,h,count)){free(h);return NULL;}
 if(h)qsort(h,*count,sizeof(*h),chl_cmp64);
#else
 for(unsigned i=0;h && i<v->n;i++){char *code=chl_dup(v,v->e[i].cs,v->e[i].cl);if(!code){free(h);return NULL;}h[i]=bb_cheat_hash(code);free(code);}
 if(h)qsort(h,v->n,sizeof(*h),chl_cmp64);
#endif
 return h;
}
void bb_cheats_enter(bb_cheats *c) {
 bb_cheatdb db;uint32_t record;
 if(c->list||!c->has_db||!c->path||!chl_view(c))return;
#ifdef BB_CHEAT_EXTENDED_KEY
 unsigned hide_count;
 uint64_t *hide=chl_hide(c,&hide_count);
#else
 uint64_t *hide=chl_hide(c);
#endif
 if(!hide){c->unavailable=true;return;}
 c->unavailable=false;
 unsigned next=BB_CHEATDB_PACK;
 while(bb_cheatdb_open_next(&db,c->db_path,&next)) {
  int found;
#ifdef BB_CHEAT_EXTENDED_KEY
  if(c->has_extended_key)found=bb_cheatdb_find_extended(&db,c->db_extended_key,&record);
  else
#endif
   found=bb_cheatdb_find_checked(&db,c->db_key,&record);
  if(found>0)c->list=bb_cheatlist_open(&db,&record,1,hide,
#ifdef BB_CHEAT_EXTENDED_KEY
                                      hide_count,
#else
                                      c->v->n,
#endif
                                      true);
  if(c->list)break;
  bb_cheatdb_close(&db);
  if(!found){c->unavailable=false;break;}   /* a valid list can omit this game */
  c->unavailable=true;
 }
 if(c->list)c->unavailable=false;
 free(hide);
}
/* The screen closes: the bundled list and the view go (what is on is in the file and in the core). */
void bb_cheats_leave(bb_cheats *c) {
 bb_cheatlist_close(c->list);c->list=NULL;
 chl_view_free(c);
}
unsigned bb_cheats_count(const bb_cheats *c) {
 bb_cheats *m=(bb_cheats *)c;
 return (chl_view(m)?m->v->nown:0)+bb_cheatlist_count(c->list);
}
const char *bb_cheats_label(bb_cheats *c,unsigned i) {
 if(!chl_view(c))return "";
 struct bb_cheats_view *v=c->v;
 if(i>=v->nown) {
  const char *row=bb_cheatlist_row(c->list,i-v->nown,NULL);
  return row?row:"";
 }
 if(!v->ring && !(v->ring=malloc((size_t)RING_SLOTS*(NAME_MAX_BYTES+1))))return "";
 char *slot=v->ring+(size_t)(v->ring_i++%RING_SLOTS)*(NAME_MAX_BYTES+1);
 const chl_ent *e=&v->e[v->own[i]];
 memcpy(slot,v->buf+e->ns,e->nl);slot[e->nl]=0;
 return slot;
}
NOINL bool chl_row_on(const bb_cheats *c,unsigned row) {
 const chl_add *a=chl_add_row(c->v,row);
 int k=a?chl_find_num(c->v,a->num):NONE;
 return k>=0 && chl_live(c,&c->v->e[k]);
}
bool bb_cheats_enabled(const bb_cheats *c,unsigned i) {
 bb_cheats *m=(bb_cheats *)c;
 if(!chl_view(m))return false;
 return i<m->v->nown?chl_live(m,&m->v->e[m->v->own[i]]):chl_row_on(m,i-m->v->nown);
}
const char *bb_cheats_note(bb_cheats *c,unsigned i) {
 char type=0;
 if(chl_view(c) && i>=c->v->nown)bb_cheatlist_row(c->list,i-c->v->nown,&type);
 return bb_cheatdb_type_note(type);
}
/* ---- editing: new bytes made from the old ones, written whole, then read back as the view ---- */
/* the file's text with [at,at+del) replaced by ins */
NOINL char *chl_splice(const struct bb_cheats_view *v,uint32_t at,uint32_t del,const char *ins,uint32_t il,uint32_t *nl) {
 *nl=v->len-del+il;
 char *t=malloc((size_t)*nl+1);
 if(!t)return NULL;
 memcpy(t,v->buf,at);memcpy(t+at,ins,il);memcpy(t+at+il,v->buf+at+del,v->len-at-del);t[*nl]=0;
 return t;
}
NOINL bool chl_write(const char *path,const char *buf,uint32_t len) {
 FILE *f=safe_begin(path);
 bool ok=f && fwrite(buf,1,len,f)==len && !ferror(f);
 if(f && !ok)safe_finish(f,path,false);
 return ok && safe_finish(f,path,true);
}
typedef struct {uint32_t at,del;const char *ins;uint32_t il;} chl_edit_t;
/* the edits applied from the last place to the first (at the same place the first listed goes first), so each keeps the places of the rest */
NOINL char *chl_splice_all(const struct bb_cheats_view *v,chl_edit_t *ed,unsigned n,uint32_t *nl) {
 struct bb_cheats_view mid=*v;char *cur=NULL;
 if(n==2 && ed[0].at<ed[1].at){chl_edit_t t=ed[0];ed[0]=ed[1];ed[1]=t;}
 for(unsigned i=0;i<n;i++) {
  uint32_t l=0;
  char *nb=chl_splice(&mid,ed[i].at,ed[i].del,ed[i].ins,ed[i].il,&l);
  free(cur);
  if(!nb)return NULL;
  cur=nb;mid.buf=cur;mid.len=l;
 }
 *nl=mid.len;
 return cur;
}
NOINL bool chl_remove_file(const char *path) {
 return !remove(path) || errno==ENOENT;
}
/* nb replaces the file: refused when it grows past what the next start would read, or when the file is not as it was read.
 * A file that was not there and has nothing left in it is not there again. */
NOINL bool chl_commit(bb_cheats *c,char *nb,uint32_t nl) {
 struct bb_cheats_view *v=c->v;
 if(!nb)return false;
 if(nl>BB_CHEATS_FILE_MAX && nl>v->len){c->refused=CHL_FULL;free(nb);return false;}
 bool gone=!nl && v->born;
 if(!chl_unchanged(c) || !(gone?chl_remove_file(c->path):chl_write(c->path,nb,nl))){free(nb);return false;}
 free(v->buf);v->buf=nb;v->len=nl;v->exists=!gone;
 chl_parse(c);   /* written; when this fails (memory) the view is read again when asked */
 return true;
}
NOINL bool chl_commit_edits(bb_cheats *c,chl_edit_t *ed,unsigned n) {
 uint32_t nl=0;
 char *nb=chl_splice_all(c->v,ed,n,&nl);
 return chl_commit(c,nb,nl);
}
NOINL bool chl_edit(bb_cheats *c,uint32_t at,uint32_t del,const char *ins,uint32_t il) {
 chl_edit_t ed={at,del,ins,il};
 return chl_commit_edits(c,&ed,1);
}
NOINL const char *chl_eol(const struct bb_cheats_view *v) {return v->crlf?"\r\n":"\n";}
/* the enable value of entry e: flipped in place; an entry with no enable line gets one after its last line */
NOINL bool chl_set_enable(bb_cheats *c,const chl_ent *e,bool on) {
 struct bb_cheats_view *v=c->v;char line[64];const char *old=v->buf+e->es;
 const char *word=on?(e->has_en && e->el==1 && *old=='0'?"1":"true"):(e->has_en && e->el==1 && *old=='1'?"0":"false");
 if(e->has_en) {
  if(!on && e->el<5 && v->len-e->el+5>BB_CHEATS_FILE_MAX)word="0";   /* the file stays inside what is read */
  return chl_edit(c,e->es,e->el,word,(uint32_t)strlen(word));
 }
 const char *eol=chl_eol(v);
 bool open_end=e->last>0 && v->buf[e->last-1]!='\n';
 int n=snprintf(line,sizeof(line),"%s" "cheat%u_enable = %s%s",open_end?eol:"",e->num,word,eol);
 return chl_edit(c,e->last,0,line,(uint32_t)n);
}
#ifndef BB_RESIDENT_MODULE_BUILD
const char *bb_cheat_file_limit_message(void) { return "Too many cheats on at once. Turn one off first."; }
#endif
bool bb_cheat_file_open(bb_cheats *c,const char *system,const char *key) {
 if(!chl_id_ok(system)||!chl_id_ok(key))return false;
#if BB_PROGRESS_PATHS
 const bbp_game *game=BBP_GAME(system,key);
 const bbp_playthrough first={game,BBP_FIRST_PLAYTHROUGH,game && game->progress_dir?BBP_INITIAL_GENERATION:0};
 if(!game||!chl_find_slot_path(c,&first))return false;
#else
#ifdef BB_CHEAT_EXTENDED_KEY
 if(!chl_find_path(c,BBP_GAME(system,key)))return false;
#else
 if(!chl_find_path(c,system,key))return false;
#endif
#endif
 if(chl_view(c))return true;
 free(c->path);c->path=NULL;return false;
}
int bb_cheat_file_rows(bb_cheats *c) { return chl_view(c)?(int)c->v->nown:-1; }
const char *bb_cheat_file_code(bb_cheats *c,unsigned row,size_t *size,bool *enabled) {
 if(!chl_view(c)||row>=c->v->nown)return NULL;
 const chl_ent *e=&c->v->e[c->v->own[row]];
 *size=e->cl;*enabled=e->on;return c->v->buf+e->cs;
}
bool bb_cheat_file_enable(bb_cheats *c,unsigned row,bool enabled) {
 if(!chl_view(c)||row>=c->v->nown)return false;
 const chl_ent e=c->v->e[c->v->own[row]];return chl_set_enable(c,&e,enabled);
}
NOINL int chl_free_number(const struct bb_cheats_view *v) {
 for(unsigned i=0;i<USER_INDEX_MAX;i++)if(!(v->used[i>>3]>>(i&7)&1))return (int)i;
 return NONE;
}
/* the first number past every key the file uses (skip: not that one) */
NOINL unsigned chl_used_end(const struct bb_cheats_view *v,int skip) {
 for(int i=USER_INDEX_MAX-1;i>=0;i--)if(i!=skip && (v->used[i>>3]>>(i&7)&1))return (unsigned)i+1;
 return 0;
}
/* the count line made to say n: in place, or at the top when the file has none; false: nothing to change */
NOINL bool chl_count_edit(const struct bb_cheats_view *v,unsigned n,char *txt,chl_edit_t *e) {
 int k;
 if(v->hfound) {
  if(v->hcount==n)return false;
  k=snprintf(txt,40,"%u",n);
  *e=(chl_edit_t){v->hs,v->hl,txt,(uint32_t)k};
  return true;
 }
 k=snprintf(txt,40,"cheats = %u%s",n,chl_eol(v));
 *e=(chl_edit_t){v->bom,0,txt,(uint32_t)k};
 return true;
}
#ifdef BB_CHEAT_EXTENDED_KEY
PROBE_MENU_CODE static int chl_bound_text(char *t,size_t room,unsigned num,const uint8_t *bound_key,const char *eol)
{
 char text[33];
 chl_cart_hex(text,bound_key);
 return snprintf(t,room,"cheat%u_bb_cart = \"%s\"%s",num,text,eol);
}
#endif
NOINL char *chl_entry_text(const struct bb_cheats_view *v,unsigned num,const char *name,const char *code,bool on,bool open_end,uint32_t *il
#ifdef BB_CHEAT_EXTENDED_KEY
 ,const uint8_t *bound_key
#endif
) {
 const char *eol=chl_eol(v);size_t cap=strlen(name)+strlen(code)+160;
#ifdef BB_CHEAT_EXTENDED_KEY
 if(bound_key)cap+=64;
#endif
 char *t=malloc(cap);
 if(!t)return NULL;
 int n=snprintf(t,cap,"%scheat%u_desc = \"%s\"%scheat%u_code = \"%s\"%scheat%u_enable = %s%s",open_end?eol:"",num,name,eol,num,code,eol,num,on?"true":"false",eol);
#ifdef BB_CHEAT_EXTENDED_KEY
 if(bound_key)n+=chl_bound_text(t+n,cap-(size_t)n,num,bound_key,eol);
#endif
 *il=(uint32_t)n;
 return t;
}
/* a new entry at the end of the file; its number is the first no key uses, and the count line says at least how many numbers are used */
NOINL bool chl_append(bb_cheats *c,const char *name,const char *code,bool on,unsigned *num_out,unsigned *pre
#ifdef BB_CHEAT_EXTENDED_KEY
 ,bool bundled
#endif
) {
 struct bb_cheats_view *v=c->v;chl_edit_t ed[2];char txt[40];uint32_t il=0;
 int num=chl_free_number(v);
 if(num<0){c->refused=CHL_FULL;return false;}
 bool open_end=v->len>0 && v->buf[v->len-1]!='\n';
 char *text=chl_entry_text(v,(unsigned)num,name,code,on,open_end,&il
#ifdef BB_CHEAT_EXTENDED_KEY
  ,bundled && c->has_extended_key?c->db_extended_key:NULL
#endif
 );
 if(!text)return false;
 ed[0]=(chl_edit_t){v->len,0,text,il};
 unsigned want=chl_used_end(v,NONE),n=1;
 if(want<(unsigned)num+1)want=(unsigned)num+1;
 if(v->hfound && v->hcount>want)want=v->hcount;
 if(chl_count_edit(v,want,txt,&ed[1]))n=2;
 *num_out=(unsigned)num;*pre=open_end?(unsigned)strlen(chl_eol(v)):0;
 bool ok=chl_commit_edits(c,ed,n);
 free(text);
 return ok;
}
/* ---- switching ---- */
NOINL bool chl_may_switch_on(bb_cheats *c,const char *code) {
 if(c->valid && !c->valid(code)){c->refused=BB_CHEATS_REFUSED_CODE;return false;}
 if(chl_active(c)>=c->max_active){c->refused="Too many cheats on at once. Turn one off first.";return false;}
 return true;
}
NOINL void chl_unforce(bb_cheats *c,unsigned num) {
 for(unsigned i=0;i<c->nforced;i++)if(c->forced[i]==num)c->forced[i]=c->forced[--c->nforced];
}
#if BB_PROGRESS_PATHS
static PROBE_MENU_CODE bool chl_flip_own_slot(bb_cheats *c,unsigned i) {
 struct bb_cheats_view *v=c->v;
 const chl_ent e=v->e[v->own[i]];
 uint64_t h=chl_span_hash(v->buf+e.cs,e.cl);
 if(!chl_slot_seed(c))return false;
 if(chl_live(c,&e)) {
  bool had=chl_slot_has(v,h);
  chl_slot_drop(v,h);
  if(!chl_slot_save(c)){if(had)chl_slot_put(v,h);return false;}
  for(unsigned j=0;j<v->n;j++)if(chl_span_hash(v->buf+v->e[j].cs,v->e[j].cl)==h)v->e[j].on=false;
  return true;
 }
 if(e.on && !e.bad){chl_unforce(c,e.num);return true;}
 char *code=chl_dup(v,e.cs,e.cl);
 bool ok=code && chl_may_switch_on(c,code);
 free(code);
 if(!ok)return false;
 bool had=chl_slot_has(v,h);
 if(!chl_slot_put(v,h))return false;
 if(!chl_slot_save(c)){if(!had)chl_slot_drop(v,h);return false;}
 for(unsigned j=0;j<v->n;j++)if(chl_span_hash(v->buf+v->e[j].cs,v->e[j].cl)==h){v->e[j].on=true;v->e[j].bad=false;}
 return true;
}
#endif
NOINL bool chl_flip_own(bb_cheats *c,unsigned i) {
 const chl_ent e=c->v->e[c->v->own[i]];
#ifdef BB_CHEAT_EXTENDED_KEY
 if(e.layout_refused){c->refused=BB_CHEATS_REFUSED_CODE;return false;}
#endif
#if BB_PROGRESS_PATHS
 if(chl_has_slot(c))return chl_flip_own_slot(c,i);
#endif
 if(chl_live(c,&e))return chl_set_enable(c,&e,false);
 if(e.on && !e.bad){chl_unforce(c,e.num);return true;}   /* the file says on: only the core was told otherwise */
 char *code=chl_dup(c->v,e.cs,e.cl);
 bool ok=code && chl_may_switch_on(c,code) && chl_set_enable(c,&e,true);
 free(code);
 return ok;
}
/* room for one more switch made in this screen, asked before the file is changed so that noting it cannot fail */
NOINL bool chl_add_room(struct bb_cheats_view *v) {
 if(v->nadd<v->addcap)return true;
 unsigned cap=v->addcap?v->addcap*2:8;
 chl_add *g=realloc(v->add,(size_t)cap*sizeof(*g));
 if(!g)return false;
 v->add=g;v->addcap=cap;
 return true;
}
/* a bundled description may not hold what a .cht line cannot */
NOINL void chl_clean_name(char *s) {
 for(;*s;s++)if(*s=='"'||*s=='\r'||*s=='\n')*s='\'';
}
#if BB_PROGRESS_PATHS
static PROBE_MENU_CODE bool chl_bundled_on_slot(bb_cheats *c,unsigned row) {
 char *name=NULL,*code=bb_cheatlist_code(c->list,row,&name);
 bool ok=code && name && *code;
 if(ok)chl_clean_name(name);
 if(!ok)c->refused="Could not read the cheat list.";
 unsigned num=0,pre=0;
 ok=ok && chl_may_switch_on(c,code) && chl_add_room(c->v) && chl_slot_seed(c);
 if(ok){
  uint64_t h=bb_cheat_hash(code);
  bool had=chl_slot_has(c->v,h);
  /* Append to the shared Cheats.cht with enable=false so other slots start off, then record ON in this slot's Cheats on.ini. */
  ok=chl_slot_put(c->v,h) && chl_append(c,name,code,false,&num,&pre
#ifdef BB_CHEAT_EXTENDED_KEY
   ,true
#endif
  );
  if(ok){
   if(!chl_slot_save(c)){if(!had)chl_slot_drop(c->v,h);ok=false;}
   else{
    c->v->add[c->v->nadd++]=(chl_add){(uint16_t)num,row,(uint8_t)pre};
    if(!chl_parse(c))c->v->stale=true;
   }
  } else if(!had)chl_slot_drop(c->v,h);
 }
 free(code);free(name);
 return ok;
}
#endif
NOINL bool chl_bundled_on(bb_cheats *c,unsigned row) {
#if BB_PROGRESS_PATHS
 if(chl_has_slot(c))return chl_bundled_on_slot(c,row);
#endif
 char *name=NULL,*code=bb_cheatlist_code(c->list,row,&name);
 bool ok=code && name && *code;
 if(ok)chl_clean_name(name);
 if(!ok)c->refused="Could not read the cheat list.";
 unsigned num=0,pre=0;
 ok=ok && chl_may_switch_on(c,code) && chl_add_room(c->v) && chl_append(c,name,code,true,&num,&pre
#ifdef BB_CHEAT_EXTENDED_KEY
  ,true
#endif
 );
 if(ok) {
  c->v->add[c->v->nadd++]=(chl_add){(uint16_t)num,row,(uint8_t)pre};
  if(!chl_rows(c->v))c->v->stale=true;   /* read again when asked */
 }
 free(code);free(name);
 return ok;
}
/* the count line after an entry of this screen went: what the file had, or what the keys left need; or no line when there was none and no key is left */
NOINL bool chl_count_after(const struct bb_cheats_view *v,unsigned gone,char *txt,chl_edit_t *e) {
 unsigned want=chl_used_end(v,(int)gone);
 if(v->h0found && v->h0count>want)want=v->h0count;
 if(!v->hfound)return false;
 if(!v->h0found && !v->plain && v->nadd==1){*e=(chl_edit_t){v->hls,v->hend-v->hls,"",0};return true;}   /* the line this screen made, with nothing else needing it */
 if(v->h0found && v->h0len!=255 && (want==v->h0count || (!v->plain && v->nadd==1))){   /* the file's own text, when this screen's switch is the last change */
  if(v->hl==v->h0len && !memcmp(v->buf+v->hs,v->h0,v->h0len))return false;
  *e=(chl_edit_t){v->hs,v->hl,v->h0,v->h0len};return true;
 }
 if(v->hcount==want)return false;
 int k=snprintf(txt,40,"%u",want);
 *e=(chl_edit_t){v->hs,v->hl,txt,(uint32_t)k};
 return true;
}
/* the number of the entry this screen made that starts at `at` (the file's end of the one before it), or NONE */
NOINL int chl_next_block(const struct bb_cheats_view *v,uint32_t at) {
 for(unsigned i=0;i<v->nadd;i++) {
  int k=chl_find_num(v,v->add[i].num);
  if(k>=0 && v->e[k].first==at)return (int)v->add[i].num;
 }
 return NONE;
}
/* off again: the entry this screen made goes, and so do the line end and the count line it needed */
NOINL bool chl_bundled_off(bb_cheats *c,chl_add *a) {
 struct bb_cheats_view *v=c->v;chl_edit_t ed[2];char txt[40];
 int k=chl_find_num(v,a->num);
 if(k<0)return false;
 const chl_ent e=v->e[k];const chl_add keep=*a;
#if BB_PROGRESS_PATHS
 if(chl_has_slot(c)){
  uint64_t h=chl_span_hash(v->buf+e.cs,e.cl);
  bool had=chl_slot_has(v,h);
  chl_slot_drop(v,h);
  if(!chl_slot_save(c)){if(had)chl_slot_put(v,h);return false;}
 }
#endif
 bool tail=e.last==v->len && e.first>=keep.pre;   /* nothing follows: the line end this one came with goes too; else it separates what follows */
 int next=keep.pre && !tail?chl_next_block(v,e.last):NONE;   /* a block of this screen right after: it takes over that line end */
 uint32_t from=tail?e.first-keep.pre:e.first;
 ed[0]=(chl_edit_t){from,e.last-from,"",0};
 if(!chl_commit_edits(c,ed,chl_count_after(v,keep.num,txt,&ed[1])?2:1))return false;
 if(next>=0)for(unsigned i=0;i<c->v->nadd;i++)if(c->v->add[i].num==next)c->v->add[i].pre=keep.pre;
 chl_unforce(c,keep.num);
 *a=c->v->add[--c->v->nadd];   /* the last record takes its place */
 if(!chl_rows(c->v))c->v->stale=true;   /* read again when asked */
 return true;
}
bool bb_cheats_toggle(bb_cheats *c,unsigned i) {
 c->refused=NULL;
 if(!chl_view(c) || i>=bb_cheats_count(c))return false;
 unsigned own=c->v->nown;
 chl_add *a=i>=own?chl_add_row(c->v,i-own):NULL;
 bool ok=i<own?chl_flip_own(c,i):a?chl_bundled_off(c,a):chl_bundled_on(c,i-own);
 if(ok && !chl_apply(c)) {   /* the file changed and the core was not told: read the file again and tell it, once */
  if(c->v)c->v->stale=true;
  if(!chl_apply(c)){c->refused="Could not apply the change. Close the list and open it again.";return false;}
 }
 return ok;
}
void bb_cheats_force_off(bb_cheats *c,unsigned i) {
 if(!chl_view(c))return;
 struct bb_cheats_view *v=c->v;int k=NONE;
 if(i<v->nown)k=(int)v->own[i];
 else{const chl_add *a=chl_add_row(v,i-v->nown);if(a)k=chl_find_num(v,a->num);}
 if(k>=0 && !chl_forced(c,v->e[k].num)) {
  uint16_t *g=realloc(c->forced,(size_t)(c->nforced+1)*sizeof(*g));
  if(g){c->forced=g;g[c->nforced++]=v->e[k].num;}
 }
 bb_cheats_apply(c);
}
bool bb_cheats_add(bb_cheats *c,const char *name,const char *code) {
 c->refused=NULL;unsigned num,pre;
 if(c->path && chl_text_ok(code) && c->valid && !c->valid(code)){c->refused=BB_CHEATS_REFUSED_CODE;return false;}
 if(!c->path || !chl_text_ok(name)||!chl_text_ok(code)||strlen(name)>128||strlen(code)>1023||!chl_view(c))return false;
 bool ok=chl_append(c,name,code,false,&num,&pre
#ifdef BB_CHEAT_EXTENDED_KEY
  ,false
#endif
 );
 if(ok && c->v)c->v->plain=true;   /* the count line is the player's now */
 return ok;
}
const char *bb_cheats_refusal(const bb_cheats *c) {return c->refused?c->refused:"Could not save cheats";}
