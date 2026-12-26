#include "bb_update.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <openssl/evp.h>
static const char valid[]="{\"title_id\":\"000400000B0B0B00\",\"title_version\":\"16401\",\"version\":\"1.0.1\",\"size\":\"9000\",\"sha256\":\"0000000000000000000000000000000000000000000000000000000000000000\",\"url\":\"https://github.com/BreadChaser/BreadBox/releases/download/v1.0.1/BreadBox.cia\"}";
static unsigned calls,fail;
static bool phase(void *ctx){(void)ctx;calls++;return calls!=fail;}
static void replace(char *out,const char *needle,const char *replacement)
{
 const char *p=strstr(valid,needle);assert(p);size_t n=p-valid;
 memcpy(out,valid,n);strcpy(out+n,replacement);strcat(out,p+strlen(needle));
}
static bool utf8_valid_str(const char *s)
{
 for(size_t i=0;s[i];){
  unsigned char c=(unsigned char)s[i];
  if(c<0x80)i++;
  else if(c>=0xc2 && c<=0xdf){if(((unsigned char)s[i+1]&0xc0)!=0x80)return false;i+=2;}
  else if(c>=0xe0 && c<=0xef){if(((unsigned char)s[i+1]&0xc0)!=0x80 || ((unsigned char)s[i+2]&0xc0)!=0x80)return false;i+=3;}
  else if(c>=0xf0 && c<=0xf4){if(((unsigned char)s[i+1]&0xc0)!=0x80 || ((unsigned char)s[i+2]&0xc0)!=0x80 || ((unsigned char)s[i+3]&0xc0)!=0x80)return false;i+=4;}
  else return false;
 }
 return true;
}
static void test_notes_helpers(const char *whatsnew_path)
{
 char out[512];
 const char *good_url="https://github.com/BreadChaser/BreadBox/releases/download/v1.0.1/BreadBox.cia";
 assert(bb_update_notes_url(good_url,out,sizeof(out)));
 assert(!strcmp(out,"https://github.com/BreadChaser/BreadBox/releases/download/v1.0.1/whatsnew.txt"));
 /* Exact capacity succeeds; 1 byte short fails. */
 assert(bb_update_notes_url(good_url,out,strlen(good_url)+1));
 assert(!bb_update_notes_url(good_url,out,strlen(good_url)));
 assert(!bb_update_notes_url(NULL,out,sizeof(out)));
 assert(!bb_update_notes_url(good_url,NULL,sizeof(out)));
 assert(!bb_update_notes_url(good_url,out,0));
 const char *tag_url="https://github.com/BreadChaser/BreadBox/releases/download/v1.2_3+rc-4/BreadBox.cia";
 assert(bb_update_notes_url(tag_url,out,sizeof(out)));
 assert(!strcmp(out,"https://github.com/BreadChaser/BreadBox/releases/download/v1.2_3+rc-4/whatsnew.txt"));
 const char *bad_urls[]={
  "",
  "http://github.com/BreadChaser/BreadBox/releases/download/v1.0.1/BreadBox.cia",
  "https://github.com/BreadChaser/Other/releases/download/v1.0.1/BreadBox.cia",
  "https://github.com/BreadChaser/BreadBox/releases/download/v1.0.1/Other.cia",
  "https://github.com/BreadChaser/BreadBox/releases/download/../BreadBox.cia",
  "https://github.com/BreadChaser/BreadBox/releases/download/./BreadBox.cia",
  "https://github.com/BreadChaser/BreadBox/releases/download/v1/extra/BreadBox.cia",
  "https://github.com/BreadChaser/BreadBox/releases/download/v1.0.1/BreadBox.cia?x=1",
  "https://github.com/BreadChaser/BreadBox/releases/download/v1.0.1/BreadBox.cia#top",
  "https://github.com/BreadChaser/BreadBox/releases/download/v1 0/BreadBox.cia",
  "http://127.0.0.1/../BreadBox.cia",
  "http://127.0.0.1/v1/../BreadBox.cia",
  "http://127.0.0.1/./BreadBox.cia",
  "http://127.0.0.1.evil/BreadBox.cia"
 };
 for(unsigned i=0;i<sizeof(bad_urls)/sizeof(*bad_urls);i++)assert(!bb_update_notes_url(bad_urls[i],out,sizeof(out)));
#ifdef BB_UPDATE_DEV_URL
 assert(bb_update_notes_url("http://127.0.0.1/BreadBox.cia",out,sizeof(out)));
 assert(!strcmp(out,"http://127.0.0.1/whatsnew.txt"));
 assert(bb_update_notes_url("http://127.0.0.1/v1/BreadBox.cia",out,sizeof(out)));
 assert(!strcmp(out,"http://127.0.0.1/v1/whatsnew.txt"));
#else
 assert(!bb_update_notes_url("http://127.0.0.1/BreadBox.cia",out,sizeof(out)));
#endif
 /* Real generated whatsnew.txt from CHANGELOG.md. */
 char lines[BB_UPDATE_NOTE_MAX][BB_UPDATE_NOTE_LINE_LEN];
 if(whatsnew_path){   /* the generated file itself: every bullet is one line, in order */
  FILE *wf=fopen(whatsnew_path,"rb");assert(wf);
  char buf[BB_UPDATE_NOTES_BYTES_MAX];size_t got=fread(buf,1,sizeof(buf),wf);fclose(wf);
  assert(got>0 && got<sizeof(buf));
  unsigned n=bb_update_notes_parse(buf,got,lines,BB_UPDATE_NOTE_MAX);
  assert(n>0 && n<=BB_UPDATE_NOTE_MAX);
  size_t first=strcspn(buf,"\n");
  assert(first && first<BB_UPDATE_NOTE_LINE_LEN && strlen(lines[0])==first && !memcmp(lines[0],buf,first));
  for(unsigned i=0;i<n;i++)assert(lines[i][0] && utf8_valid_str(lines[i]));
 }
 /* Plain bullets, markdown clutter, BOM, CRLF, section cutoff. */
 const char *md="\xef\xbb\xbf# Release\r\n## v0.9.7\r\n---\r\n- First   item\r\n* Second\titem\r\n+ Third item\r\n\xe2\x80\xa2 Fourth item\r\n```\r\n### Details\r\n- Should not appear\r\n## v0.9.6\r\n- Old release\r\n";
 unsigned n=bb_update_notes_parse(md,strlen(md),lines,BB_UPDATE_NOTE_MAX);
 assert(n==4);
 assert(!strcmp(lines[0],"First item"));
 assert(!strcmp(lines[1],"Second item"));
 assert(!strcmp(lines[2],"Third item"));
 assert(!strcmp(lines[3],"Fourth item"));
 /* UTF-8 truncation: 2-byte, 3-byte, and 4-byte chars never split a codepoint. */
 char utf8_long[512];
 const char *units[]={"é","日","🎮"};
 for(unsigned u=0;u<3;u++){
  utf8_long[0]=0;
  for(int k=0;k<40;k++)strcat(utf8_long,units[u]);
  n=bb_update_notes_parse(utf8_long,strlen(utf8_long),lines,BB_UPDATE_NOTE_MAX);
  assert(n==1 && strlen(lines[0])<BB_UPDATE_NOTE_LINE_LEN && utf8_valid_str(lines[0]));
  assert(strlen(lines[0])>=3 && !strcmp(lines[0]+strlen(lines[0])-3,"..."));
 }
 /* Max-line clamping. */
 char many[1024]="";
 for(int i=0;i<30;i++){char row[32];snprintf(row,sizeof(row),"- Line %d\n",i+1);strcat(many,row);}
 assert(bb_update_notes_parse(many,strlen(many),lines,BB_UPDATE_NOTE_MAX)==BB_UPDATE_NOTE_MAX);
 assert(!strcmp(lines[0],"Line 1") && !strcmp(lines[23],"Line 24"));
 assert(bb_update_notes_parse(many,strlen(many),lines,5)==5);
 /* Reject empty, whitespace/headings-only, NUL, binary, invalid UTF-8, oversize. */
 assert(!bb_update_notes_parse(NULL,1,lines,BB_UPDATE_NOTE_MAX));
 assert(!bb_update_notes_parse("ok",2,NULL,BB_UPDATE_NOTE_MAX));
 assert(!bb_update_notes_parse("ok",0,lines,BB_UPDATE_NOTE_MAX));
 assert(!bb_update_notes_parse("ok",2,lines,0));
 assert(!bb_update_notes_parse("   \r\n\t\n# Only heading\n---\n",27,lines,BB_UPDATE_NOTE_MAX));
 assert(!bb_update_notes_parse("abc\0def",7,lines,BB_UPDATE_NOTE_MAX));
 assert(!bb_update_notes_parse("abc\x01""def",7,lines,BB_UPDATE_NOTE_MAX));
 assert(!bb_update_notes_parse("abc\x7f""def",7,lines,BB_UPDATE_NOTE_MAX));
 assert(!bb_update_notes_parse("bad\xff""utf8",8,lines,BB_UPDATE_NOTE_MAX));
 assert(!bb_update_notes_parse("bad\xc0\xaf""overlong",13,lines,BB_UPDATE_NOTE_MAX));
 assert(!bb_update_notes_parse("bad\xed\xa0\x80""surr",10,lines,BB_UPDATE_NOTE_MAX));
 assert(!bb_update_notes_parse("bad\xe2\x80",5,lines,BB_UPDATE_NOTE_MAX));
 char *huge=malloc(BB_UPDATE_NOTES_BYTES_MAX+2);assert(huge);
 memset(huge,'a',BB_UPDATE_NOTES_BYTES_MAX+1);huge[BB_UPDATE_NOTES_BYTES_MAX+1]=0;
 assert(!bb_update_notes_parse(huge,BB_UPDATE_NOTES_BYTES_MAX+1,lines,BB_UPDATE_NOTE_MAX));
 free(huge);
}
int main(int argc,char **argv)
{
 bb_update_manifest m;assert(bb_update_manifest_parse(valid,strlen(valid),&m));assert(m.version==16401 && m.size==9000);
 /* 0.9.6 compatibility: update.json has exactly 6 keys and strictly rejects unknown keys. */
 {
  char extra[4096];
  replace(extra,"BreadBox.cia\"}","BreadBox.cia\",\"notes\":\"hi\"}");
  assert(!bb_update_manifest_parse(extra,strlen(extra),&m));
  replace(extra,"BreadBox.cia\"}","BreadBox.cia\",\"whatsnew\":\"hi\"}");
  assert(!bb_update_manifest_parse(extra,strlen(extra),&m));
 }
 assert(bb_update_newer(BB_UPDATE_TITLE,16401,16400));
 assert(!bb_update_newer(BB_UPDATE_TITLE,16400,16400));assert(!bb_update_newer(BB_UPDATE_TITLE,16399,16400));assert(!bb_update_newer(BB_UPDATE_TITLE,65536,16400));assert(!bb_update_newer(BB_UPDATE_TITLE+1,16401,16400));
 /* The updater's plain number comparison, unchanged since 0.9.4, already orders the new title numbers
  * (tools/build/title-version.py); these cases document that, they test no new updater code. */
 assert(bb_update_newer(BB_UPDATE_TITLE,25743,25697));   /* 0.9.5 over 0.9.4.18 */
 assert(bb_update_newer(BB_UPDATE_TITLE,25743,25742));   /* 0.9.5 over 0.9.4.63 */
 assert(!bb_update_newer(BB_UPDATE_TITLE,25743,25746));  /* 0.9.4 -> 0.9.5.3 is past 0.9.5 */
 /* Test consoles past 0.9.5 (25744+) are never offered the 0.9.5 release:
  * the updater reports up to date and installs nothing. */
 assert(!bb_update_newer(BB_UPDATE_TITLE,25743,25744) && !bb_update_newer(BB_UPDATE_TITLE,25743,25806));
 assert(!bb_update_newer(BB_UPDATE_TITLE,25743,25743));
 /* Test numbers go on past 0.9.5.63 (owner, 2026-11-20): a test console on 0.9.6.1 (25808) is offered neither
  * 0.9.5 nor 0.9.6 (25807): up to date, nothing installed (only an FBI delete brings a release back). */
 assert(!bb_update_newer(BB_UPDATE_TITLE,25743,25808) && !bb_update_newer(BB_UPDATE_TITLE,25807,25808));
 assert(bb_update_newer(BB_UPDATE_TITLE,25871,25808));   /* 0.9.7 over 0.9.6.1 */
 assert(bb_update_newer(BB_UPDATE_TITLE,25807,25743));   /* 0.9.6 over 0.9.5 */
 assert(bb_update_newer(BB_UPDATE_TITLE,25807,25746));   /* 0.9.6 over 0.9.5.3 */
 assert(bb_update_newer(BB_UPDATE_TITLE,25679,16790));   /* the Old's pre-0.9.0 series is older than any release */
 for(size_t n=0;n<strlen(valid);n++)assert(!bb_update_manifest_parse(valid,n,&m));
 char bad[4096];
 const char *pairs[][2]={{"16401","65536"},{"16401","016401"},{"16401","-1"},{"9000","67108865"},{"9000","0"},{"9000","1e6"},{"000400000B0B0B00","000400000C3D3D00"},{"1.0.1","1\\u002e0"},{"https://github.com/BreadChaser/BreadBox/","http://github.com/BreadChaser/BreadBox/"},{"BreadBox.cia","Other.cia"},{"title_id","other"},{"size","title_version"},{"1.0.1","bad version"},{"16401","42949672960"},{"BreadChaser/BreadBox/","BreadChaser/Other/"},{"github.com/","github.com.evil/"},{"BreadBox.cia","BreadBox.cia?download=1"},{"BreadBox.cia","BreadBox.cia#fragment"},{"0000000000000000000000000000000000000000000000000000000000000000","FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF"}};
 for(unsigned i=0;i<sizeof(pairs)/sizeof(*pairs);i++){replace(bad,pairs[i][0],pairs[i][1]);assert(!bb_update_manifest_parse(bad,strlen(bad),&m));}
 const char *tags[]={"../../../../Evil/Repo/raw/main","v1/../../../Evil","%2e%2e/%2e%2e/x",".","..","%2e","v1%2f..","v1%2Fother","v1%5cother","","v1/extra","v1?x","v1#x"};
 for(unsigned i=0;i<sizeof(tags)/sizeof(*tags);i++){
  replace(bad,"v1.0.1",tags[i]);assert(!bb_update_manifest_parse(bad,strlen(bad),&m));
  char asset[1024],out[512];snprintf(asset,sizeof(asset),"{\"browser_download_url\":\"https://github.com/BreadChaser/BreadBox/releases/download/%s/update.json\"}",tags[i]);
  assert(!bb_update_release_asset(asset,strlen(asset),out,sizeof(out)));
 }
 replace(bad,"v1.0.1","v1.2_3+rc-4");assert(bb_update_manifest_parse(bad,strlen(bad),&m));
 memset(bad,' ',sizeof(bad));assert(!bb_update_manifest_parse(bad,sizeof(bad),&m));
 memcpy(bad,valid,sizeof(valid));bad[10]=0;assert(!bb_update_manifest_parse(bad,strlen(valid),&m));
 snprintf(bad,sizeof(bad),"%s garbage",valid);assert(!bb_update_manifest_parse(bad,strlen(bad),&m));
 const char release[]="{\"tag_name\":\"v1.0.1\",\"assets\":[{\"name\":\"BreadBox.cia\",\"size\":9000},{\"name\":\"update.json\",\"browser_download_url\":\"https://github.com/BreadChaser/BreadBox/releases/download/v1.0.1/update.json\"}]}";
 char url[512];assert(bb_update_release_asset(release,strlen(release),url,sizeof(url)));assert(strstr(url,"/update.json"));
 for(size_t n=0;n<strlen(release);n++)assert(!bb_update_release_asset(release,n,url,sizeof(url)));
 assert(!bb_update_release_asset("{}",2,url,sizeof(url)));
 bb_update_ops ops={phase,phase,phase,phase,NULL};
 for(fail=0;fail<=4;fail++){
  calls=0;bb_update_machine machine={BB_UPDATE_DOWNLOAD};
  for(unsigned step=0;step<4;step++){
   bb_update_state before=machine.state;unsigned c=calls;
   bb_update_step(&machine,&ops,false);assert(machine.state==before && calls==c);
   bb_update_step(&machine,&ops,true);
  }
  assert(machine.state==(fail?BB_UPDATE_FAILED:BB_UPDATE_RELAUNCH));assert(calls==(fail?fail:4));
  bb_update_step(&machine,&ops,true);assert(calls==(fail?fail:4));
 }
 assert(bb_update_known_answer());
 assert(argc==3 || argc==4);FILE *f=fopen(argv[1],"wb");assert(f);for(unsigned i=0;i<9000;i++)fputc('Z',f);fclose(f);
 test_notes_helpers(argc==4?argv[3]:NULL);
 assert(bb_update_manifest_parse(valid,strlen(valid),&m));
 unsigned char bytes[9000],hash[32];memset(bytes,'Z',sizeof(bytes));unsigned len;assert(EVP_Digest(bytes,sizeof(bytes),hash,&len,EVP_sha256(),NULL));
 for(unsigned i=0;i<32;i++)sprintf(m.sha256+i*2,"%02x",hash[i]);
 assert(bb_update_hash(argv[1],&m));
 f=fopen(argv[1],"r+b");assert(f);fputc('Y',f);fclose(f);assert(bb_update_hash_check(argv[1],&m)==BB_UPDATE_HASH_MISMATCH);
 f=fopen(argv[1],"r+b");assert(f);fputc('Z',f);fclose(f);
 m.size--;assert(!bb_update_hash(argv[1],&m));m.size+=2;assert(!bb_update_hash(argv[1],&m));m.size--;m.sha256[0]^=1;assert(!bb_update_hash(argv[1],&m));assert(!bb_update_hash(argv[2],&m));assert(bb_update_hash_check(argv[2],&m)==BB_UPDATE_HASH_IO);
 puts("PASS: manifest/JSON bounds, title version, SHA-256/parser self-test, SHA/size, all pipeline failures, never-in-game");
}
