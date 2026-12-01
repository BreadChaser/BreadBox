#include "gba_cheat_code.h"
#include "cold_code.h"
#include <stdint.h>
#include <string.h>
BB_MENU_OBJECT;
enum { MAX_WORDS = 64, CODE_MAX = 1024 };

static BB_MENU_CODE bool hex(char c){return (c>='0'&&c<='9')||(c>='a'&&c<='f')||(c>='A'&&c<='F');}
static BB_MENU_CODE unsigned digit(char c){return (unsigned)(c<='9'?c-'0':(c|32)-'a'+10);}

/* gba-core/cheats.c cheat_parse, step for step: every character that is not a hex digit is a space, and a word is
 * sscanf("%08x %04hx") at a position that moves on by exactly 13, then over spaces. What it would not parse is not valid. */
static BB_MENU_CODE bool words_of(const char *code,uint32_t *addr,uint16_t *val,unsigned *count)
{
 size_t len=strlen(code);
 char buf[CODE_MAX];
 if(len>=CODE_MAX)return false;
 for(size_t i=0;i<=len;i++)buf[i]=hex(code[i])?code[i]:(code[i]?' ':0);
 size_t pos=0;unsigned n=0;
 while(pos<len){
  size_t p=pos;uint32_t x=0;unsigned d=0,y=0,e=0;
  while(buf[p]==' ')p++;
  while(d<8 && hex(buf[p])){x=x*16+digit(buf[p]);p++;d++;}
  if(!d)break;
  while(buf[p]==' ')p++;
  while(e<4 && hex(buf[p])){y=y*16+digit(buf[p]);p++;e++;}
  if(!e)break;
  addr[n]=x;val[n]=(uint16_t)y;n++;
  pos+=13;
  while(pos<len && buf[pos]==' ')pos++;
  if(n>=MAX_WORDS)break;
 }
 *count=n;
 return n && pos>=len;
}

/* the bytes a write may reach in each region (main RAM, I/O, palette, video RAM, object RAM, cartridge RAM); 0: not writable */
static BB_MENU_CODE uint32_t region_size(uint32_t addr)
{
 switch((addr>>24)&15){
 case 2:return 0x40000;
 case 3:return 0x8000;
 case 4:return 0x400;
 case 5:return 0x400;
 case 6:return 0x18000;
 case 7:return 0x400;
 case 14:return 0x10000;
 }
 return 0;
}
static BB_MENU_CODE bool can_read(uint32_t addr){unsigned r=(addr>>24)&15;return r>=2 && r<=14;}
static BB_MENU_CODE bool fits(uint32_t addr,uint32_t first_offset_extra,uint32_t bytes)
{
 uint32_t size=region_size(addr),off=(addr&0xFFFFFF)+first_offset_extra;
 return size && (addr&0xFFFFFF)<size && off+bytes<=size;
}
static BB_MENU_CODE bool conditional(uint32_t op){return op==7||op==10||op==11||op==12||op==13||op==15;}
static BB_MENU_CODE bool payload_word(uint32_t addr){uint32_t op=addr>>28;return op!=1 && op!=9;}   /* the core scans every word for a master hook and for a seed */

BB_MENU_CODE bool gba_cheat_code_valid(const char *code)
{
 uint32_t addr[MAX_WORDS];uint16_t val[MAX_WORDS];unsigned n=0;
 if(!code || !words_of(code,addr,val,&n))return false;
 for(unsigned i=0;i<n;i++){
  uint32_t op=addr[i]>>28,a=addr[i]&0x0FFFFFFF;
  if(op==9)return false;
  if(op==0||op==1)continue;
  if(op==13){if(addr[i]!=0xD0000020u || !val[i] || val[i]>0x3FF || (val[i]&(val[i]-1)))return false;continue;}
  if(op==4||op==5){
   if(i && conditional(addr[i-1]>>28))return false;   /* a false check skips one word, not the payload words after it */
   if(!region_size(a))return false;
   if(op==4){
    if(i+1>=n || !payload_word(addr[i+1]))return false;
    uint32_t count=addr[i+1]&0xFFFF,step=val[i+1];
    if(!count || count>0x400 || !fits(a,(count-1)*step,2))return false;
    i++;
   }else{
    uint32_t bytes=(uint32_t)val[i]*2,need=(bytes+5)/6;
    if(!val[i] || i+need>n-1 || !fits(a,0,bytes))return false;
    for(uint32_t k=1;k<=need;k++)if(!payload_word(addr[i+k]))return false;
    i+=need;
   }
   continue;
  }
  if(conditional(op)){if(!can_read(a))return false;continue;}
  /* the writes: 3 is a byte, 2, 6 and 8 half-words at the address as given (not aligned), E adds to a half-word or, at an odd address, to a word */
  uint32_t width=op==3?1:(op==14 && (a&1))?4:2;
  uint32_t base=op==14?(a&~1u):a;
  if(op!=2 && op!=3 && op!=6 && op!=8 && op!=14)return false;
  if(!fits(base,0,width))return false;
 }
 return true;
}
