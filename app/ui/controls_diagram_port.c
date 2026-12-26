/* The Controls screen, app side: the import table the controls_diagram overlay draws through (one frame with the
 * connected side bar, the look's colors, a few primitives), and the call that opens it. The models stay in the
 * systems; the overlay only sees the request a system fills in. A shared drawing surface: every number is a token. */
#include <citro2d.h>
#include <libretro.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "app_input.h"
#include "app_config.h"
#include "app_log.h"
#include "bb_pause.h"
#include "bb_settings.h"
#include "controls_diagram_overlay.h"
#include "control_model.h"
#include "controls_screen.h"
#include "cold_code.h"
#include "devtools.h"
#include "libui.h"
#include "page_turn.h"
#include "r15_screens.h"
#include "settings_turn.h"
#include "theme.h"
#include "theme_assets.h"
#include "theme_pack.h"
#include "ui.h"
#include "ui_font.h"
#include "ui_mark.h"
#include "ui_pause.h"
#include "uisound.h"

BB_MENU_OBJECT_TEXT_CONST;
#define CDP_ZERO 0
#define CDP_Z_TEXT 0.58f
#define CDP_DESIGN_X 84                 /* where the drawing's content starts, against the page's content corner */
static bool cdp_game;
static bool cdp_quit;      /* the app is closing (or the dev remote left): the caller returns true */
static bool cdp_remote;    /* the dev remote took the screen: no page navigation back */

#ifdef __3DS__
_Static_assert((int)C2D_AlignCenter==CD_TEXT_CENTER && (int)C2D_AlignRight==CD_TEXT_RIGHT,"Controls text flags");
static bool apt_loop(void)
{
 if(dev_tick(cdp_game)){cdp_quit=true;return false;}
 if(dev_ui_pending()){cdp_remote=true;return false;}
 if(!bb_settings_turn()){cdp_quit=true;return false;}
 return true;
}

/* The 2DS has no hinge: its own drawing. A test build can force it with a marker file (no 2DS in the emulator). */
static bool is_slate(void)
{
 u8 model=BB_CONSOLE_MODEL_OLD3DS;
#ifdef BB_MENU_OVERLAY_TEST
 FILE *f=fopen("sdmc:/3ds/BreadBox/test-slate","rb");
 if(f){fclose(f);return true;}
#endif
 return R_SUCCEEDED(CFGU_GetSystemModel(&model)) && model==BB_CONSOLE_MODEL_OLD2DS;
}
extern bool bb_rewind_active(void);
extern bool ui_play_slot_offered(int,int,bool) __attribute__((weak));
static bool origin(int *dx,cd_panel_style *style)
{
 r15_frame_geo f;
 r15_frame_active(&f);
 *dx=(int)f.content.x-CDP_DESIGN_X;
 *style=(cd_panel_style){f.rail_side==BB_THEME_RAIL_RIGHT,g_cfg.show_fps==UI_PLAY_DETAIL_FPS_MODE,
                         cdp_game,cdp_game && bb_rewind_active(),f.hand_drawn,control_cartridge_fps(),ui_play_slot_offered,
                         r15_play_panel_geometry,ui_play_geometry};
 return ((input_keys_down()|input_keys_held())&KEY_TOUCH)!=CDP_ZERO;
}
static void top(void *unused)
{
 (void)unused;
 if(cdp_game && bb_pause_scene_top(NULL))return;
 if(!bb_settings_child_top())libui_draw_backdrop();
}
typedef struct { const char *title,*scope,*notice;const ui_button_t *bar;int nbar;void (*draw)(void *);void *ud; } frame_ctx;
static void bottom(void *p)
{
 frame_ctx *f=p;
 ui_begin();
 bool tabs=bb_scope_diagram_active();
 r15_bar_card_draw_cb(NULL,tabs?NULL:f->title,tabs?NULL:f->scope,f->notice,CDP_ZERO,CDP_ZERO,NULL,NULL,f->bar,f->nbar);
 f->draw(f->ud);
 if(tabs)bb_scope_draw();
}
static uint32_t frame(const char *title,const char *scope,const char *notice,const ui_button_t *bar,int nbar,cd_navigation nav,
 void (*draw)(void *),void *ud,int *tx,int *ty)
{
 frame_ctx f={.title=title,.scope=scope,.notice=notice,.bar=bar,.nbar=nbar,.draw=draw,.ud=ud};
 if(!cdp_game)music_update();
 ui_begin();
 ui_page_present(false,top,bottom,&f);
 input_poll();
 u32 keys=input_keys_down();
 bool modal=nav==CD_NAV_PICKER;
 if(!modal && nav!=CD_NAV_HOTKEYS && keys && bb_scope_diagram_active()){
  keys=bb_scope_diagram_keys(keys,nav==CD_NAV_TOP);
  if(!keys)return CDP_ZERO;
 }
 if((keys|input_keys_held())&KEY_TOUCH) {
  touchPosition tp;
  hidTouchRead(&tp);
  u32 rail=modal || !(keys&KEY_TOUCH)?CDP_ZERO:r15_bar_card_touch_rail(f.bar,f.nbar,(float)tp.px,(float)tp.py);
  if(rail)keys=(keys&~KEY_TOUCH)|rail;
  else {*tx=tp.px;*ty=tp.py;if(!(keys&KEY_TOUCH))keys|=CD_KEY_DRAG;}
 }
 return ui_swap_keys(keys,UI_SWAP_MENU);
}
static bool confirm_reset(const char *title,const char *body,bool game)
{
 return ui_confirm_destructive(title,body,"Reset","Keep",game);
}
static void sfx(int event){sfx_play(event==CD_SFX_ERROR?SFX_ERROR:event==CD_SFX_VALUE?SFX_VALUE:SFX_MOVE);}

/* ---- primitives ---- */
static void p_line(int x0,int y0,int x1,int y1,uint32_t c,int thick)
{
 C2D_DrawLine((float)x0,(float)y0,c,(float)x1,(float)y1,c,(float)thick,CDP_Z_TEXT);
}
static void p_dot(int cx,int cy,int r,uint32_t c){C2D_DrawCircleSolid((float)cx,(float)cy,CDP_Z_TEXT,(float)r,c);}
static void p_rect(int x,int y,int w,int h,uint32_t c){C2D_DrawRectSolid((float)x,(float)y,CDP_Z_TEXT,(float)w,(float)h,c);}
static const bb_theme_colors *popup(const r15_rect *card)
{
 C2D_Flush();
 if(!card){C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_ALL);return NULL;}
 C3D_DepthTest(false,GPU_ALWAYS,GPU_WRITE_COLOR);
 return &theme_pack_active()->colors;
}

static const cd_ink ink BB_MENU_CONST={
 .save=C2D_ViewSave,.restore=C2D_ViewRestore,.translate=C2D_ViewTranslate,.scale=C2D_ViewScale,
 .room=theme_is_room,.icon=ui_icon_draw,.save_icon=UI_ICON_SAVE,.load_icon=UI_ICON_LOAD,.highlight=r15_chrome_draw_highlight_at
};

const bb_controls_diagram_platform bb_controls_diagram_platform_3ds BB_MENU_CONST={
 .apt_loop=apt_loop,.frame=frame,.theme=theme_pack_active,.origin=origin,.confirm_reset=confirm_reset,.sfx=sfx,
 .rect=p_rect,.line=p_line,.dot=p_dot,.text=ui_text_body,.width=ui_body_width,.baseline=ui_face_baseline,.symbol=ui_input_symbol,.mark=ui_mark_row,.ink=&ink,.popup=popup,
};

#endif

/* Open the screen. true: the app is closing (the caller leaves too). */
bool bb_controls_screen_open(bb_controls_diagram_request *request,bool show_game)
{
 if(!bb_settings_visible())return true;
#ifdef __3DS__
 request->slate=is_slate();
#endif
 cdp_game=show_game;cdp_quit=cdp_remote=false;
 ui_page_navigate(PAGE_CONTROLS_OPEN);
 ui_swap_enter();
 const bb_overlay_imports imports={.abi=BB_CONTROLS_DIAGRAM_ABI,.size=sizeof(bb_controls_diagram_platform_3ds),.table=&bb_controls_diagram_platform_3ds};
 unsigned result=CDP_ZERO;
 bb_overlay_status status=bb_menu_overlay_call("controls_diagram",BB_OVERLAY_TAG_CONTROLS,&imports,request,&result);
 if(status!=BB_OVERLAY_OK || result==UINT32_MAX) {
  log_printf("controls ovl %d/%u\n",(int)status,result);
  if(!bb_settings_visible())return true;
  (void)ui_confirm_page("Controls","Not available right now","A  Done","B  Close",show_game);
  if(!bb_settings_visible())return true;
 }
 if(cdp_quit)return true;
 if(!cdp_remote){ui_page_navigate(PAGE_CONTROLS_BACK);ui_swap_enter();}
 return false;
}
