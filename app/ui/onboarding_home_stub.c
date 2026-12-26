/* App-side trampolines for Onboarding & Info screens living in romfs:/modules/home.bbh
 * (0x0d200000, Home-only 1 MiB window). Every trampoline refuses to load home.bbh during
 * gameplay and degrades safely when home.bbh is unavailable. GPL-2.0-or-later. */
#include "bb_registry.h"
#include "bb_setup_view.h"
#include "breadbox_credits.h"
#include "cold_code.h"
#include "home_image.h"
#include "home_presentation.h"
#include "welcome_card.h"

BB_MENU_OBJECT_TEXT_CONST;

static bool whatsnew_prepare_pending BB_LATE_BSS;

static BB_MENU_CODE const bb_home_exports *ensure_home(void)
{
 if(!bb_home_image_loaded()) {
  if(!bb_home_image_allowed(bb_session_active()))
   return NULL;
  if(!bb_home_image_load())
   return NULL;
  const bb_home_exports *exp = bb_home_image_exports();
  if(exp && whatsnew_prepare_pending) {
   whatsnew_prepare_pending = false;
   exp->whatsnew_prepare();
  }
  return exp;
 }
 return bb_home_image_exports();
}

BB_MENU_CODE void bb_welcome_boot(bool had_config, unsigned brought)
{
 const bb_home_exports *exp = ensure_home();
 if(exp)
  exp->welcome_boot(had_config, brought);
}

BB_MENU_CODE unsigned bb_welcome_boot_kinds(void)
{
 const bb_home_exports *exp = bb_home_image_exports();
 return exp ? exp->welcome_boot_kinds() : 0u;
}

BB_MENU_CODE void bb_welcome_seen(void)
{
 const bb_home_exports *exp = ensure_home();
 if(exp)
  exp->welcome_seen();
}

BB_MENU_CODE int bb_welcome_pages(unsigned brought)
{
 const bb_home_exports *exp = bb_home_image_exports();
 return exp ? exp->welcome_pages(brought) : (brought ? 3 : 2);
}

BB_MENU_CODE int bb_welcome_step(int page, int pages, unsigned keys)
{
 const bb_home_exports *exp = bb_home_image_exports();
 return exp ? exp->welcome_step(page, pages, keys) : BB_WELCOME_STAY;
}

BB_MENU_CODE int bb_welcome_games(int count, const char *games_dir, char *title, size_t title_cap,
                                  char *l1, char *l2, size_t cap, bb_welcome_measure measure,
                                  void *ud, float box)
{
 const bb_home_exports *exp = ensure_home();
 if(exp)
  return exp->welcome_games(count, games_dir, title, title_cap, l1, l2, cap, measure, ud, box);
 if(title && title_cap)
  title[0] = 0;
 if(l1 && cap)
  l1[0] = 0;
 if(l2 && cap)
  l2[0] = 0;
 return 0;
}

BB_MENU_CODE int bb_welcome_brought(char *l1, char *l2, size_t cap, unsigned kinds,
                                    bb_welcome_measure measure, void *ud, float box)
{
 const bb_home_exports *exp = ensure_home();
 if(exp)
  return exp->welcome_brought(l1, l2, cap, kinds, measure, ud, box);
 if(l1 && cap)
  l1[0] = 0;
 if(l2 && cap)
  l2[0] = 0;
 return 0;
}

BB_MENU_CODE float welcome_card_measure(const char *s, void *ud)
{
 const bb_home_exports *exp = bb_home_image_exports();
 return exp ? exp->welcome_card_measure(s, ud) : 0.0f;
}

BB_MENU_CODE float welcome_card_width(void)
{
 const bb_home_exports *exp = bb_home_image_exports();
 return exp ? exp->welcome_card_width() : 0.0f;
}

BB_MENU_CODE u32 welcome_card_keys(const ui_button_t *bar, int n, u32 keys)
{
 const bb_home_exports *exp = bb_home_image_exports();
 return exp ? exp->welcome_card_keys(bar, n, keys) : keys;
}

BB_MENU_CODE void welcome_card_draw(const shelf_card *c, const ui_button_t *bar, int n)
{
 const bb_home_exports *exp = ensure_home();
 if(exp)
  exp->welcome_card_draw(c, bar, n);
}

BB_MENU_CODE void welcome_card_systems(shelf_card *c)
{
 const bb_home_exports *exp = ensure_home();
 if(exp)
  exp->welcome_card_systems(c);
}

BB_MENU_CODE void bb_whatsnew_boot(bool had_config)
{
 const bb_home_exports *exp = ensure_home();
 if(exp)
  exp->whatsnew_boot(had_config);
}

BB_MENU_CODE void bb_whatsnew_prepare(void)
{
 const bb_home_exports *exp = bb_home_image_exports();
 if(!exp) {
  whatsnew_prepare_pending = true;
  return;
 }
 whatsnew_prepare_pending = false;
 exp->whatsnew_prepare();
}

BB_MENU_CODE void bb_whatsnew_exit(void)
{
 whatsnew_prepare_pending = false;
 const bb_home_exports *exp = bb_home_image_exports();
 if(exp)
  exp->whatsnew_exit();
}

/* Returned from app .rodata so callers never retain a pointer into home.bbh. */
BB_MENU_CODE const char *bb_whatsnew_label(void)
{
 return "What's new";
}

BB_MENU_CODE void bb_whatsnew_open(void)
{
 const bb_home_exports *exp = ensure_home();
 if(exp)
  exp->whatsnew_open();
}

BB_MENU_CODE void bb_whatsnew_room(int screen, bool ready, void (*present)(void (*)(void *)))
{
 const bb_home_exports *exp = (screen || ready || present) ? ensure_home() : bb_home_image_exports();
 if(exp)
  exp->whatsnew_room(screen, ready, present);
}

BB_MENU_CODE void bb_setup_draw_selected_cover(int game)
{
 const bb_home_exports *exp = bb_home_image_exports();
 if(exp)
  exp->setup_draw_selected_cover(game);
}

BB_MENU_CODE float home_boot_progress(void)
{
 const bb_home_exports *exp = ensure_home();
 return exp ? exp->home_boot_progress() : 1.0f;
}

BB_MENU_CODE void bb_background_work_open(void (*top)(void *), void *context)
{
 const bb_home_exports *exp = ensure_home();
 if(exp)
  exp->background_work_open(top, context);
}

BB_MENU_CODE bool home_setup_frame(bool *setup_seen, bool *first_frame,
                                   void (*present)(void (*bottom)(void *)))
{
 const bb_home_exports *exp = ensure_home();
 return exp ? exp->home_setup_frame(setup_seen, first_frame, present) : false;
}

BB_MENU_CODE bool home_refresh_game_list(void)
{
 const bb_home_exports *exp = ensure_home();
 return exp ? exp->home_refresh_game_list() : false;
}

BB_MENU_CODE void home_welcome_collection_poll(void)
{
 const bb_home_exports *exp = ensure_home();
 if(exp)
  exp->home_welcome_collection_poll();
}

BB_MENU_CODE void bb_credits_run(void)
{
 const bb_home_exports *exp = ensure_home();
 if(exp)
  exp->credits_run();
}

BB_MENU_CODE void bb_install_help_run(void)
{
 const bb_home_exports *exp = ensure_home();
 if(exp)
  exp->install_help_run();
}

BB_MENU_CODE void bb_first_run_set_fresh(bool fresh)
{
 const bb_home_exports *exp = ensure_home();
 if(exp)
  exp->first_run_set_fresh(fresh);
}

BB_MENU_CODE bool bb_welcome_pending(void)
{
 const bb_home_exports *exp = bb_home_image_exports();
 return exp ? exp->welcome_pending() : false;
}

BB_MENU_CODE bool bb_first_run_browse(bool room_ready)
{
 const bb_home_exports *exp = bb_home_image_exports();
 return exp ? exp->first_run_browse(room_ready) : false;
}

BB_MENU_CODE bool bb_first_run_hold(bool browse)
{
 const bb_home_exports *exp = ensure_home();
 return exp ? exp->first_run_hold(browse) : false;
}
