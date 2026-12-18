#include <stdlib.h>
#include "bb_feature_ui.h"
#include "bb_pause.h"
#include "retro_host.h"
#include "cold_code.h"
BB_MENU_OBJECT;   /* all menu code: its strings and tables go to the linker gaps */
#include "gba_saveid.h"
#include "gba_cheat_code.h"
extern const bb_retro_core bb_retro_gba;
/* gpSP keeps 20 cheats on at once (gba-core/cheats.h MAX_CHEATS). The bundled list is keyed by the CRC-32 of the
 * whole cartridge file, so only the retail dump a list was made for gets it (a ROM hack that keeps its base game's
 * code does not). */
enum { GBA_CHEATS_ON = 20 };
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
__attribute__((noinline,section(".bb_menu.text.gba_cheats_open_crc"))) void bb_gba_cheats_open_game_crc(bb_cheats *c,const bbp_game *game,uint32_t crc,void (*reset)(void),void (*set)(unsigned,bool,const char *)){
#else
__attribute__((noinline,section(".bb_menu.text.gba_cheats_open_crc"))) void bb_gba_cheats_open_crc(bb_cheats *c,const char *key,uint32_t crc,void (*reset)(void),void (*set)(unsigned,bool,const char *)){
#endif
 uint8_t db_key[4]={(uint8_t)(crc>>24),(uint8_t)(crc>>16),(uint8_t)(crc>>8),(uint8_t)crc};
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 bb_cheats_open_game(c,game,reset,set,"romfs:/cheats/gba.bbc",crc?db_key:NULL,GBA_CHEATS_ON,gba_cheat_code_valid);
#else
 bb_cheats_open_with(c,"gba",key,reset,set,"romfs:/cheats/gba.bbc",crc?db_key:NULL,GBA_CHEATS_ON,gba_cheat_code_valid);
#endif
}
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
BB_MENU_CODE void bb_gba_cheats_open_game(bb_cheats *c,const bbp_game *game,void (*reset)(void),void (*set)(unsigned,bool,const char *)){
 bb_gba_cheats_open_game_crc(c,game,gba_saveid_open_crc(),reset,set);
}
BB_MENU_CODE void bb_gba_cheats_open_for(bb_cheats *c,const char *key,void (*reset)(void),void (*set)(unsigned,bool,const char *)){
 const bbp_game game={.system=GBA_SYSTEM_ID,.key=key,.progress_dir=gba_saveid_progress_folder(key)};
 bb_gba_cheats_open_game(c,&game,reset,set);
}
#else
BB_MENU_CODE void bb_gba_cheats_open_for(bb_cheats *c,const char *key,void (*reset)(void),void (*set)(unsigned,bool,const char *)){
 bb_gba_cheats_open_crc(c,key,gba_saveid_open_crc(),reset,set);
}
#endif
BB_MENU_CODE void bb_gba_cheats_open(const char *key){
 if(!bb_active_cheats)bb_active_cheats=calloc(1,sizeof(*bb_active_cheats));
 if(bb_active_cheats)bb_gba_cheats_open_for(bb_active_cheats,key,bb_retro_gba.cheat_reset,bb_retro_gba.cheat_set);
 else if(bb_retro_gba.cheat_reset)bb_retro_gba.cheat_reset();   /* no memory for the list: no cheats, the game runs */
}
BB_MENU_CODE void bb_gba_cheats_close(void){if(bb_active_cheats){bb_cheats_close(bb_active_cheats);free(bb_active_cheats);bb_active_cheats=NULL;}}
