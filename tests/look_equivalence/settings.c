/* Compare the production Settings controller, input, cards and config writer. */
#define BB_UI_TRACE_HOST
#define BB_SETTINGS_EQ
#define main settings_contract_main
#include "../settings_b/model.c"
#undef main
#include "../../app/ui/ui_trace.c"
static unsigned step, config_commits;
static settings_state test_state;   /* the Settings state is heap-held in the app (state_ptr); the test owns one */
int __real_rename(const char *from,const char *to);
int __wrap_rename(const char *from,const char *to)
{
 int result=__real_rename(from,to);
 if(!result && !strcmp(from,PSX3D_CONFIG ".tmp") && !strcmp(to,PSX3D_CONFIG))config_commits++;
 return result;
}
static uint32_t file_hash(void)
{
 FILE *f=fopen(PSX3D_CONFIG,"rb");if(!f)return 0;
 uint32_t h=2166136261u;char line[1024];
 while(fgets(line,sizeof(line),f))if(strncmp(line,"theme=",6))for(const char *p=line;*p;p++)h=(h^(unsigned char)*p)*16777619u;
 fclose(f);return h;
}
static bool quiet;   /* a check whose frames differ between the looks by design: not part of the compared trace */
static void snapshot(const char *event)
{
 draw_bottom(&test_state);
 if(quiet)return;
 /* The active look value is intentionally different; every other field is compared. */
 if(level(&test_state)->page==PAGE_CUSTOMIZE) {
  ui_trace_begin("Customize",test_state.count,level(&test_state)->selected,(int)test_state.list.scroll_target);
  trace_state.card=true;
  for(int i=0;i<test_state.count;i++)ui_trace_row(i,test_state.rows[i].row.label,i?test_state.rows[i].row.value:"Theme",test_state.rows[i].row.kind==BB_ROW_HEADING);
  ui_button_t b[UI_BAR_MAX];int n=settings_bar(&test_state,b);for(int i=0;i<n;i++)ui_trace_button(b[i].key,b[i].label,0,0,0,0);
 }
 printf("%u %s %s effects=%d/%d/%d/%d/%d/%d file=%u\n",step++,event,ui_trace_json(),changed,cleared,resets,updates_opened,welcome_opened,folders_requested,file_hash());
}
static bool key(u32 k,const char *name)
{
 fake_down=k;fake_held=0;host_menu_key=0;input_poll();bool resume=false;
 bool running=settings_act(&test_state,settings_keys(&test_state),NULL,&resume);
 if(running){   /* the frames as the app draws them after a press (a quarter second, 60 a second): no forced settle */
  for(int frame=0;frame<15;frame++){host_clock_skip+=SYSCLOCK_ARM11/60;ui_card_update(&test_state.list,level(&test_state)->selected,test_state.count);}
  snapshot(name);
 }
 return running;
}
static void target(int id)
{
 int row=-1;for(int i=0;i<test_state.count;i++)if(test_state.rows[i].row.id==id)row=i;
 assert(row>=0);int guard=0;
 while(level(&test_state)->selected!=row){assert(++guard<200);key(level(&test_state)->selected<row?KEY_DOWN:KEY_UP,"focus");}
}
/* the list looks, as trunk: Down pressed while tapping a heading above the cursor lands on the row above it */
static void heading_tap(void)
{
 if(!theme_is_room()) {
  int h=-1;for(int i=1;i+1<test_state.count;i++)if(test_state.rows[i].row.kind==BB_ROW_HEADING && test_state.rows[i-1].row.kind!=BB_ROW_HEADING){h=i;break;}
  assert(h>0);
  settings_level *l=level(&test_state);const int kept=l->selected;const uint32_t heard=trace_state.sounds;l->selected=h+1;
  ui_card_update(&test_state.list,l->selected,test_state.count);
  fake_touch=(touchPosition){UI_CARD_X+20,UI_CARD_ROWS_Y+(int)lroundf((h+0.5f-test_state.list.scroll)*UI_CARD_ROW)};
  fake_down=KEY_DOWN|KEY_TOUCH;fake_held=0;host_menu_key=0;input_poll();
  settings_keys(&test_state);assert(l->selected==h-1);
  l->selected=kept;fake_down=0;trace_state.sounds=heard;   /* the Room skips this check: keep the looks' sounds alike */
 }
}
static void touch_focus(int id)
{
 target(id);int i=level(&test_state)->selected;
 int origin=theme_is_room()?UI_ROOM_CARD_ROWS_Y:UI_CARD_ROWS_Y;
 fake_touch=(touchPosition){UI_CARD_X+20,origin+(int)lroundf((i+0.5f-test_state.list.scroll)*UI_CARD_ROW)};
 key(KEY_TOUCH,"touch");
}
#include "game_shortcuts.inc"
int main(int argc,char **argv)
{
 assert(argc==2);assert(!FT_Init_FreeType(&ft));
 assert(!FT_New_Face(ft,getenv("PSX3D_TITLE_FONT"),0,&title_face));assert(!FT_New_Face(ft,getenv("PSX3D_BODY_FONT"),0,&body_face));
 mkdir("sdmc:",0700);mkdir("sdmc:/3ds",0700);mkdir(PSX3D_DIR,0700);
 host_menu_frames=100000;confirm_step=0;config_load();config_reset_defaults();g_cfg.theme=theme_from_saved_id(argv[1]);g_new3ds=true;room_show_hands=true;
 resume_requested=false;test_state=(settings_state){0};test_state.rows=calloc(SETTINGS_ROWS,sizeof(*test_state.rows));assert(test_state.rows);state_ptr=&test_state;active=true;push(&test_state,PAGE_TOP,NULL);
 for(int frame=0;frame<15;frame++){host_clock_skip+=SYSCLOCK_ARM11/60;ui_card_update(&test_state.list,level(&test_state)->selected,test_state.count);}   /* drawn before the first press */
 snapshot("open");
 target(APP_CUSTOMIZE);key(KEY_A,"open-customize");target(APP_THEME);key(KEY_RIGHT,"theme");key(KEY_LEFT,"theme-back");
 target(APP_HANDS);key(KEY_A,"open-hands");key(KEY_RIGHT,"skin");key(KEY_DOWN,"gloves-focus");key(KEY_RIGHT,"gloves");key(KEY_B,"back-customize");
 target(APP_HOTKEY);
 unsigned commits=config_commits;
 key(KEY_RIGHT,"hotkey");
 assert(config_commits==commits+1);
 target(APP_SIDE);
 int original_side=effective_rail_side();
 commits=config_commits;
 key(KEY_RIGHT,"touch-side");
 assert(config_commits==commits+1 && config_rail_side()!=original_side);
 key(KEY_LEFT,"touch-side-back");
 assert(config_commits==commits+2 && config_rail_side()==original_side);
 assert(contains(PSX3D_CONFIG,original_side?"action_rail_side=right\n":"action_rail_side=left\n"));
 key(KEY_B,"back-settings");
{  /* a move and A in one poll is the move only (ui_moved): a tap on another row with A on the top page: the page
     stays, nothing opens */
  target(APP_CUSTOMIZE);const int depth=test_state.depth;
  const int i=level(&test_state)->selected+1;assert(i<test_state.count);
  int origin=theme_is_room()?UI_ROOM_CARD_ROWS_Y:UI_CARD_ROWS_Y;
  fake_touch=(touchPosition){UI_CARD_X+20,origin+(int)lroundf((i+0.5f-test_state.list.scroll)*UI_CARD_ROW)};
  key(KEY_TOUCH|KEY_A,"tap-with-a");assert(test_state.depth==depth && level(&test_state)->selected==i);
 }
{  /* a fresh A on the frame a held Down repeats: the repeat moved the selection, so it is the move only */
  int exercised=0;quiet=true;const uint32_t heard=trace_state.sounds;
  const int kept[]={changed,cleared,resets,updates_opened,welcome_opened,folders_requested};
  const int kept_depth=test_state.depth,kept_sel=level(&test_state)->selected;
  for(int wait=1;wait<40;wait++) {
   target(APP_CUSTOMIZE);const int depth=test_state.depth;bool resume=false;
   fake_down=0;fake_held=KEY_DOWN;host_menu_key=0;
   for(int i=0;i<wait;i++){input_poll();settings_act(&test_state,settings_keys(&test_state),NULL,&resume);host_clock_skip+=SYSCLOCK_ARM11/60;ui_card_update(&test_state.list,level(&test_state)->selected,test_state.count);}
   if(test_state.depth!=depth)break;
   const int at=level(&test_state)->selected;
   fake_down=KEY_A;fake_held=KEY_DOWN|KEY_A;input_poll();
   settings_act(&test_state,settings_keys(&test_state),NULL,&resume);
   fake_down=fake_held=0;
   for(int frame=0;frame<15;frame++){host_clock_skip+=SYSCLOCK_ARM11/60;ui_card_update(&test_state.list,level(&test_state)->selected,test_state.count);}
   const int now=test_state.levels[depth-1].selected;   /* the page the keys were on */
   if(now!=at)exercised++;   /* the repeat frame: moved */
   assert(now==at || test_state.depth==depth);   /* never opened the row the repeat reached */
   while(test_state.depth>depth)key(KEY_B,"back");
  }
  assert(exercised>0);
  while(test_state.depth>kept_depth)key(KEY_B,"back");
  level(&test_state)->selected=kept_sel;
  for(int frame=0;frame<15;frame++){host_clock_skip+=SYSCLOCK_ARM11/60;ui_card_update(&test_state.list,kept_sel,test_state.count);}
  changed=kept[0];cleared=kept[1];resets=kept[2];updates_opened=kept[3];welcome_opened=kept[4];folders_requested=kept[5];
  quiet=false;trace_state.sounds=heard;   /* the looks' traces stay alike */
 }
 target(APP_SYSTEMS);touch_focus(APP_SYSTEMS);
 for(int system=0;system<2;system++) {
  target(APP_SYSTEM+system);key(KEY_A,"open-system");
  if(!system)heading_tap();
  if(!system) {   /* a page with sections: R (the next section) with A jumps only, nothing opens or changes */
   target(0);const int depth=test_state.depth,at=level(&test_state)->selected,was_changed=changed,was_file=(int)file_hash();
   key(KEY_R|KEY_A,"jump-with-a");
   assert(test_state.depth==depth && level(&test_state)->selected!=at && changed==was_changed && (int)file_hash()==was_file);
   target(0);
   /* Up with A on the first setting under a heading: the press wraps to the last setting (the move only), Down wraps
      back to the first past the heading, and A there acts */
   const int top=level(&test_state)->selected,before_a=changed;
   assert(top>0 && test_state.rows[top-1].row.kind==BB_ROW_HEADING);
   key(KEY_UP|KEY_A,"up-with-a");
   assert(level(&test_state)->selected==test_state.count-1 && changed==before_a);
   key(KEY_DOWN,"down-wraps-back");assert(level(&test_state)->selected==top);
   key(KEY_A,"a-on-first");assert(changed!=before_a);
   key(KEY_LEFT,"up-with-a-back");
  }
  for(int id=0;id<4;id++){target(id);key(KEY_RIGHT,"value");key(KEY_LEFT,"value-back");if(id!=3)key(KEY_X,"default");}
  key(KEY_R,"next-section");key(KEY_L,"previous-section");target(APP_ADVANCED);key(KEY_A,"advanced");target(4);key(KEY_RIGHT,"advanced-value");key(KEY_DOWN,"advanced-next");key(KEY_B,"back-system");key(KEY_B,"back-systems");
 }
 key(KEY_B,"back-settings");target(APP_COLLECTION);key(KEY_A,"collection");target(APP_IMPORT);key(KEY_A,"import");key(KEY_B,"back-settings");
 target(APP_UPDATES);key(KEY_A,"updates");target(APP_ABOUT);key(KEY_A,"about");target(APP_CREDITS);key(KEY_A,"credits");target(APP_INSTALL);key(KEY_A,"install-help");target(APP_WELCOME);key(KEY_A,"welcome");key(KEY_B,"back-settings");
 assert(!key(KEY_B,"close"));system_open(&test_state,NULL);free(test_state.rows);test_state.rows=NULL;state_ptr=NULL;active=false;
 printf("END %u file=%u\n",step,file_hash());
 game_shortcut_contract();
 return 0;
}
