/* A picture that cannot be taken never costs the save: the state and battery are written, the older postcard
 * picture stays beside them (it names the CRC of the state it belongs to and is never shown for another), and the
 * player is told once. A system without pictures leaves none behind. */
#define main legacy_check_main
#include "check.c"
#undef main
#include <sys/stat.h>
static const bb_system_t gb_system={.id="gb",.save=&ops},other_system={.id="gba",.save=&ops};
static bool picture_ok;static unsigned notices;static char last_notice[96];
static bool take_picture(uint16_t *px,unsigned *w,unsigned *h)
{
 if(!picture_ok)return false;
 *w=*h=8;for(unsigned i=0;i<64;i++)px[i]=0x7e0;return true;
}
static void note(const char *what){if(!strcmp(what,"Saved without a picture."))notices++;snprintf(last_notice,sizeof(last_notice),"%s",what);}
static bool exists(const char *path){struct stat st;return !stat(path,&st);}
static long bytes(const char *path){struct stat st;return stat(path,&st)?-1:(long)st.st_size;}
static void begin_gb(void){bb_save_picture_loss_next();begin();}   /* the Game Boy runner asks before every session */
static void fresh(const char *name,bool pictures)
{
 config.system=&gb_system;
 assert(!mkdir(name,0700) && !chdir(name));history_set_root("history");
 static unsigned char buffer[BB_THUMB_BYTES];
 config.picture=pictures?take_picture:NULL;config.picture_buffer=pictures?buffer:NULL;config.notice=note;
 notices=0;
}
int main(int argc,char **argv)
{
 assert(argc==2 && !chdir(argv[1]));char top[512];assert(getcwd(top,sizeof(top)));

 fresh("older",true);picture_ok=true;begin_gb();
 for(position=1;position<=3;position++)assert(bb_save_checkpoint(true));
 hist_entry_t older[2];static uint16_t preview[256*192];
 assert(history_list("gb-test-unique",false,older,2)==1 && older[0].thumb);
 assert(history_picture(older,preview) && preview[96*256+128]==0x7e0);
 strcpy(older[0].path,"game.state10.bak");assert(history_picture(older,preview));
 assert(bb_save_end(false));bb_save_settle();assert(!chdir(top));

 /* A Continue point with its picture, then one whose picture cannot be taken. */
 fresh("continue",true);
 picture_ok=true;begin_gb();position=1;assert(bb_save_checkpoint(true));assert(bb_save_end(false));bb_save_settle();
 assert(exists("game.state10") && exists("game.state10.thm") && !notices);
 long first=bytes("game.state10.thm");assert(first>0);
 picture_ok=false;begin_gb();position=2;assert(bb_save_checkpoint(true));assert(bb_save_end(false));bb_save_settle();
 assert(exists("game.state10"));                                         /* the Continue point is saved */
 assert(exists("game.state10.thm") && bytes("game.state10.thm")==first);  /* the older picture is kept, not removed */
 assert(notices==1 && !strcmp(last_notice,"Saved without a picture."));   /* said once */
 FILE *f=fopen("game.state10","rb");assert(f && !fseek(f,28,SEEK_SET) && fgetc(f)==2);fclose(f);
 assert(!chdir(top));

 /* A postcard written from the board. */
 fresh("postcard",true);
 picture_ok=true;begin_gb();position=1;assert(bb_save_state(3,true));assert(exists("game.state3.thm"));
 first=bytes("game.state3.thm");picture_ok=false;position=2;assert(bb_save_state(3,true));
 assert(exists("game.state3") && exists("game.state3.thm") && bytes("game.state3.thm")==first && notices==1);
 assert(!strcmp(last_notice,BB_NOTICE_NO_PICTURE));                          /* left up after the "Saved" line, not replaced by it */
 assert(bb_save_end(false));assert(!chdir(top));

 /* Opening the pause card captures the Continue point while the picture fails, then the player quits: the point is
  * saved, the older picture stays, and the card told the player when it opened (once). */
 fresh("pause",true);
 picture_ok=true;begin_gb();position=1;assert(bb_save_checkpoint(true));assert(bb_save_end(false));bb_save_settle();
 first=bytes("game.state10.thm");assert(first>0 && !notices);
 picture_ok=false;begin_gb();position=2;
 assert(bb_save_flush() && bb_save_pause_take());assert(notices==1);
 bb_save_pause_put();position=3;
 assert(bb_save_state_end(BB_SLOT_CONTINUE,true));assert(bb_save_end(false));bb_save_settle();
 assert(notices==1 && exists("game.state10") && bytes("game.state10.thm")==first);
 f=fopen("game.state10","rb");assert(f && !fseek(f,28,SEEK_SET) && fgetc(f)==2);fclose(f);
 assert(!chdir(top));

 /* No pictures at all (a system without them): none stays beside a new state, and nothing is announced. */
 fresh("none",false);
 assert(!mkdir("none-seed",0700));
 begin_gb();position=1;assert(bb_save_state(3,true));assert(!exists("game.state3.thm"));assert(!notices);
 assert(bb_save_end(false));
 /* Any other system (GBA, NES) behaves exactly as without the Game Boy warning: no notice, and the older picture
  * file is removed as before, from a Continue point, from a pause and from a postcard. */
 fresh("other",true);config.system=&other_system;   /* no request for the warning: trunk behavior */
 picture_ok=true;begin();position=1;assert(bb_save_checkpoint(true));assert(bb_save_end(false));bb_save_settle();
 assert(exists("game.state10.thm"));
 picture_ok=false;begin();position=2;assert(bb_save_checkpoint(true));assert(bb_save_end(false));bb_save_settle();
 assert(exists("game.state10") && !exists("game.state10.thm") && !notices);
 picture_ok=true;begin();position=3;assert(bb_save_checkpoint(true));assert(bb_save_end(false));bb_save_settle();assert(exists("game.state10.thm"));
 picture_ok=false;begin();position=4;assert(bb_save_flush() && bb_save_pause_take());assert(!notices);
 bb_save_pause_put();assert(bb_save_state_end(BB_SLOT_CONTINUE,true));assert(bb_save_end(false));bb_save_settle();
 assert(!notices && exists("game.state10") && !exists("game.state10.thm"));
 picture_ok=true;begin();position=1;assert(bb_save_state(3,true));assert(exists("game.state3.thm"));
 picture_ok=false;position=2;assert(bb_save_state(3,true));assert(!exists("game.state3.thm") && !notices);   /* the "Saved" line only */
 assert(bb_save_end(false));assert(!chdir(top));
 puts("save without a picture PASS");return 0;
}
