#include "bb_save.h"
#include "bb_state_disk.h"
#include "app_policy.h"
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/stat.h>

static unsigned char digest[BB_STATE_OWNER_BYTES];
static unsigned position, loads, owner_reads;
static size_t state_size(void) { return sizeof(position); }
static bool encode(void *p, size_t n, size_t *len)
{
 assert(n==sizeof(position));memcpy(p,&position,n);*len=n;return true;
}
static bb_state_result decode(const void *p, size_t n, bool keep)
{
 (void)keep;assert(n==sizeof(position));memcpy(&position,p,n);loads++;return BB_STATE_OK;
}
static bool owner(const char *key,unsigned char *out)
{
 (void)key;owner_reads++;memcpy(out,digest,sizeof(digest));return true;
}
static const bb_save_ops ops={.state_size=state_size,.state_save=encode,.state_load=decode,.state_owner=owner,.state_magic="BBGBAST1"};
static const bb_system_t system_ops={.id="test",.save=&ops};
bool breadbox_import_busy(void){return false;}
void log_printf(const char *text, ...) {(void)text;}
static void begin(const char *base)
{
 bb_save_config save={.system=&system_ops,.state_base=base,.battery_path="none.sav",.key=base,.identity=123,.content_bytes=32768,.verified_owner=digest};
 char error[128]; assert(bb_save_begin(&save,error,sizeof(error)));
 assert(!owner_reads);
}
static void preview(void)
{
 assert(!mkdir("sdmc:",0700) && !mkdir("sdmc:/3ds",0700) && !mkdir(APP_SD_ROOT,0700) &&
  !mkdir(APP_SD_ROOT "/states",0700) && !mkdir(APP_SD_ROOT "/states/test",0700));
 const char *base=APP_SD_ROOT "/states/test/first";
 const char *file=APP_SD_ROOT "/states/test/first.state10";
 const char *tmp=APP_SD_ROOT "/states/test/first.state10.tmp";
 const bb_content_id id={.key="first",.crc=123};
 begin(base);assert(bb_save_state(BB_SLOT_CONTINUE,true));assert(bb_save_end(false));
 assert(!rename(file,tmp));
 assert(bb_save_continue_peek(&system_ops,&id,digest,32768,NULL,NULL,NULL));
 digest[0]^=1;
 assert(!bb_save_continue_peek(&system_ops,&id,digest,32768,NULL,NULL,NULL));
 digest[0]^=1;
 assert(!bb_save_continue_peek(&system_ops,&id,digest,16384,NULL,NULL,NULL));
 FILE *f=fopen(tmp,"r+b");assert(f);
 assert(!fseek(f,sizeof(bb_state_header),SEEK_SET) && fputc(0x55,f)==0x55 && !fclose(f));
 assert(bb_save_continue_peek(&system_ops,&id,digest,32768,NULL,NULL,NULL));
 assert(!bb_save_continue_read(&system_ops,&id,NULL,NULL,NULL));
 f=fopen(tmp,"ab");assert(f && fputc(0,f)==0 && !fclose(f));
 assert(!bb_save_continue_peek(&system_ops,&id,digest,32768,NULL,NULL,NULL));
}
int main(int argc,char **argv)
{
 assert(argc==2 && !chdir(argv[1]));
 digest[31]=1; position=10;
 begin("first");assert(bb_save_state(0,true));assert(bb_save_end(false));
 assert(!rename("first.state0","second.state0"));
 digest[31]=2;position=20;
 begin("second");assert(!bb_save_state(0,false));assert(position==20 && !loads);assert(bb_save_end(false));
 assert(!rename("second.state0","first.state0"));
 digest[31]=1;
 begin("first");assert(bb_save_state(0,false));assert(position==10 && loads==1);assert(bb_save_end(false));
 preview();
 puts("The state service rejects another cartridge even with the same header, size and digest prefix PASS");
}
