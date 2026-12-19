/* Cartridge metadata is fixed; storage and the Settings adapter are production code. */
#include <string.h>
#include "gba_saveid.h"
#include "bb_feature_ui.h"
#include "app_main.h"
#include "app_input.h"
bool gba_saveid_path(const char *path,char id[GBA_ID_LEN]){(void)path;strcpy(id,"gbs-U3IE-01");return true;}
bool gba_saveid_open(const char *path,char id[GBA_ID_LEN]){return gba_saveid_path(path,id);}
bool gba_saveid_settings_path(const char *path,char id[GBA_ID_LEN]){return gba_saveid_path(path,id);}
bool gba_cart_header(const char *path,unsigned char head[192]){(void)path;memset(head,0,192);memcpy(head+0xac,"U3IE",4);return true;}
#include "gba_cart.h"
bool bb_index_background_start(void){return true;}
bool bb_index_cancelled(void){return false;}
bool bb_index_defer_visible(void (*fn)(void *),void *arg){fn(arg);return true;}
bool gba_cart_cached_for_launch(const char *path,gba_cart_id *cart)
{(void)path;memset(cart,0,sizeof(*cart));memcpy(cart->header+0xac,"U3IE",4);return true;}
bool gba_cart_identify(const char *p,gba_cart_id *cart)
{return gba_cart_cached_for_launch(p,cart);}
bool gba_saveid_settings_key(const gba_cart_id *cart,char id[GBA_ID_LEN])
{(void)cart;return gba_saveid_path(NULL,id);}
bb_controls bb_active_controls;
void bb_controls_device_open(bb_controls *c,const char *sys,const char *key,bool shoulders)
{
 const uint32_t keys[]={KEY_A,KEY_B,KEY_X,KEY_Y,KEY_L,KEY_R,g_new3ds?KEY_ZL:0,g_new3ds?KEY_ZR:0,KEY_START,KEY_SELECT,KEY_UP|KEY_CPAD_UP,KEY_DOWN|KEY_CPAD_DOWN,KEY_LEFT|KEY_CPAD_LEFT,KEY_RIGHT|KEY_CPAD_RIGHT};
 bb_controls_open(c,sys,key,g_new3ds?BB_NEW:BB_OLD,keys,shoulders);
}
bool bb_controls_ui(bb_controls *c,bool game){(void)c;(void)game;return false;}
void bb_menu_cheats_ui(bb_cheats *file){if(file)bb_cheats_ui(NULL,false);}
const char *bb_cheats_keyboard(bb_cheats *c){(void)c;return NULL;}
const bb_cheat_ops bb_file_cheats={0};
void bb_gba_cheats_open_crc(bb_cheats *c,const char *k,uint32_t crc,void (*r)(void),void (*s)(unsigned,bool,const char *)){(void)c;(void)k;(void)crc;(void)r;(void)s;}
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
/* The folder build: the cancellable reader, the game's folder route and controls/cheats by the game; no folders here. */
bool gba_cart_identify_cancel(const char *p,gba_cart_id *cart,bool (*cancel)(void *),void *arg){(void)cancel;(void)arg;return gba_cart_identify(p,cart);}
bbp_route_result gba_saveid_progress_route(const char *p,const gba_cart_id *c,char *folder,size_t cap,bool create)
{(void)p;(void)c;(void)create;if(cap)folder[0]=0;return BBP_ROUTE_LEGACY;}
const char *gba_saveid_progress_folder(const char *key){(void)key;return NULL;}
void bb_controls_device_open_game(bb_controls *c,const bbp_game *g,bool shoulders){bb_controls_device_open(c,g->system,g->key,shoulders);}
void bb_gba_cheats_open_game_crc(bb_cheats *c,const bbp_game *g,uint32_t crc,void (*r)(void),void (*s)(unsigned,bool,const char *))
{bb_gba_cheats_open_crc(c,g->key,crc,r,s);}
#endif
#include "../../systems/gba/gba_settings_model.c"
