#include <stdlib.h>
#include "bb_feature_ui.h"
#include "bb_pause.h"
#include "retro_host.h"
#include "cold_code.h"
BB_MENU_OBJECT;   /* all menu code: its strings and tables go to the linker gaps */
#include "gba_saveid.h"
#include "gba_cheat_code.h"
extern const bb_retro_core bb_retro_gba;
static bb_cheats *cheats;   /* on the heap while a game runs: the zeroed state this file may take is small */
/* gpSP keeps 20 cheats on at once (gba-core/cheats.h MAX_CHEATS). The bundled list is keyed by the CRC-32 of the
 * whole cartridge file, so only the retail dump a list was made for gets it (a ROM hack that keeps its base game's
 * code does not). */
enum { GBA_CHEATS_ON = 20 };
BB_MENU_CODE void bb_gba_cheats_open_for(bb_cheats *c,const char *key,void (*reset)(void),void (*set)(unsigned,bool,const char *)){
 uint32_t crc=gba_saveid_open_crc();
 uint8_t db_key[4]={(uint8_t)(crc>>24),(uint8_t)(crc>>16),(uint8_t)(crc>>8),(uint8_t)crc};
 bb_cheats_open_with(c,"gba",key,reset,set,"romfs:/cheats/gba.bbc",crc?db_key:NULL,GBA_CHEATS_ON,gba_cheat_code_valid);
}
BB_MENU_CODE void bb_gba_cheats_open(const char *key){
 if(!cheats)cheats=calloc(1,sizeof(*cheats));
 if(cheats)bb_gba_cheats_open_for(cheats,key,bb_retro_gba.cheat_reset,bb_retro_gba.cheat_set);
 else if(bb_retro_gba.cheat_reset)bb_retro_gba.cheat_reset();   /* no memory for the list: no cheats, the game runs */
}
BB_MENU_CODE void bb_gba_cheats_close(void){if(cheats){bb_cheats_close(cheats);free(cheats);cheats=NULL;}}
static BB_MENU_CODE int count(void){return cheats?(int)bb_cheats_count(cheats):0;}
static BB_MENU_CODE const char *label(int i){return cheats?bb_cheats_label(cheats,(unsigned)i):"";}
static BB_MENU_CODE const char *value(int i){return cheats && bb_cheats_enabled(cheats,(unsigned)i)?"On":"Off";}
static BB_MENU_CODE void enter(void){if(cheats)bb_cheats_enter(cheats);}
static BB_MENU_CODE void leave(void){if(cheats)bb_cheats_leave(cheats);}
static BB_MENU_CODE const char *toggle(int i){return cheats && bb_cheats_toggle(cheats,(unsigned)i)?NULL:cheats?bb_cheats_refusal(cheats):"Could not save cheats";}
static BB_MENU_CODE const char *add(void){return cheats?bb_cheats_keyboard(cheats):NULL;}
static BB_MENU_CODE const char *note(int i){return cheats?bb_cheats_note(cheats,(unsigned)i):NULL;}
BB_MENU_CONST const bb_cheat_ops bb_gba_cheats={count,label,value,toggle,add,note,enter,leave};
