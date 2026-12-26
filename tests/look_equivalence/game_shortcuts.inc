/* Exercise the command through the real Options controller, substituting the
 * editor at its platform boundary. B inside the editor returns to the caller. */
#if R15_SAVE_SLOTS
static unsigned active_slot, seen_slot, slot_opens;
static int shortcut_earlier(const char *path);
static bool slot_continue_check(const char *path,uint32_t *saved,bool (*cancel)(void *),void *arg);
static const bb_shell_ops slot_shell={.earlier_saves=shortcut_earlier,.continue_path=slot_continue_check};
#define SHORTCUT_SHELL .shell=&slot_shell,
#else
#define SHORTCUT_SHELL
#endif
static const bb_system_t shortcut_ps={SHORTCUT_SHELL .id="ps1",.name="PlayStation",.settings_model=&test_ops};
static const bb_system_t shortcut_gba={SHORTCUT_SHELL .id="gba",.name="Game Boy Advance",.settings_model=&test_ops};
static const bb_system_t *shortcut_system;
static const char *shortcut_path;
static unsigned shortcut_opens;

#if R15_SAVE_SLOTS
static void slot_shelf_top(void *ud){assert(!ud);}
static int shortcut_earlier(const char *path){assert(!strcmp(path,shortcut_path));return 1;}
static bool slot_continue_check(const char *path,uint32_t *saved,bool (*cancel)(void *),void *arg)
{
 (void)saved;
 assert(!strcmp(path,shortcut_path) && !cancel(arg));
 seen_slot=active_slot;
 return false;
}
bool bb_later_continue_idle(void){return true;}
unsigned bb_later_epoch(void){return 0;}
bool bb_index_cancelled(void){return false;}
bool bb_index_defer_low(void (*job)(void *),void *arg){job(arg);return true;}
unsigned bb_continue_slot_seen(bool reset)
{
 unsigned previous=seen_slot;
 if(reset)seen_slot=0;
 return previous;
}
unsigned bb_continue_used_seen(void){return 0x87;}
bb_slot_ui_result bb_slot_ui_open_game(const char *system,const char *path,const char *game_key,
 const char *title,int initial,bool import,int (*earlier)(const char *),void (*top)(void *))
{
 assert(!strcmp(system,shortcut_system->id) && !strcmp(path,shortcut_path));
 assert(!strcmp(game_key,shortcut_system->id) && !strcmp(title,shortcut_system->name));
 assert(!initial && !import && earlier==shortcut_earlier && top==slot_shelf_top);
 assert(!slot_opens++);
 /* The real Use action commits Active before returning the chosen slot. */
 active_slot=3;
 bb_save_slots_forget();
 fake_down=KEY_B;
 input_poll();
 assert(hidKeysDown()==KEY_B);
 fake_down=0;
 return BB_SLOT_UI_CHOSE_3;
}
#endif

const char bb_forwarder_shortcut_label[]="Home Menu shortcut";
void bb_forwarder_ui_open(const bb_system_t *sys,const char *path,const char *key,
 const char *title,void (*top)(void *),void *ud)
{
 assert(sys==shortcut_system && !strcmp(path,shortcut_path));
 assert(!strcmp(key,sys->id) && !strcmp(title,sys->name));
 assert(top && ud==&test_state);
 shortcut_opens++;
 fake_down=KEY_B;
 input_poll();
 assert(hidKeysDown()==KEY_B);
 fake_down=0;
}
static void game_shortcut_contract(void)
{
 const bb_system_t *systems[]={&shortcut_ps,&shortcut_gba};
 const char *paths[]={"sdmc:/roms/Atlas.cue","sdmc:/roms/Aster.gba"};
 quiet=true;
 for(int system=0;system<2;system++) {
  shortcut_system=systems[system];
  shortcut_path=paths[system];
  shortcut_opens=0;
#if R15_SAVE_SLOTS
  active_slot=1;
  slot_opens=0;
  bb_save_slots_forget();
#endif
  test_state=(settings_state){.context={.game=true,.path=shortcut_path,.key=shortcut_system->id,.title=shortcut_system->name}};
  test_state.rows=calloc(SETTINGS_ROWS,sizeof(*test_state.rows));assert(test_state.rows);state_ptr=&test_state;
#if R15_SAVE_SLOTS
  test_state.top=slot_shelf_top;
#endif
  assert(push(&test_state,PAGE_SYSTEM,shortcut_system));
  int found=-1;
  for(int i=0;i<test_state.count;i++) {
   if(strcmp(test_state.rows[i].row.label,"Home Menu shortcut"))continue;
   assert(found<0);
   found=i;
  }
#if R15_SAVE_SLOTS
  int slots=-1;
  for(int i=0;i<test_state.count;i++) {
   if(strcmp(test_state.rows[i].row.label,"Save slots"))continue;
   assert(slots<0);
   slots=i;
  }
  if(theme_is_room()) {
   assert(slots<0);
   char value[BB_SLOT_UI_VALUE_CAP];
   r15_row_view row=bb_save_slots_row(value,sizeof(value),1);
   assert(!strcmp(row.label,"Save slots") && !strcmp(row.value,"Slot 1 of 3 >"));
  } else {
   assert(slots==0 && found==slots+1 && test_state.rows[slots].row.kind==BB_ROW_ACTION);
   assert(level(&test_state)->selected==slots);
   snapshot("save-slots-worker-start");
   snapshot("save-slots-worker-ready");
   assert(!strcmp(settings_screen_row(&test_state,slots).value,"Slot 1 of 3 >"));
   assert(key(KEY_A,"open-save-slots"));
   assert(slot_opens==1 && test_state.depth==1 && level(&test_state)->selected==slots);
   snapshot("save-slots-after-back");
   assert(!strcmp(settings_screen_row(&test_state,slots).value,"Slot 3 of 3 >"));
  }
#endif
  if(theme_is_room()) {
   assert(found<0 && !shortcut_opens);
   r15_row_view row=bb_forwarder_shortcut_row(BB_CARD_SHORTCUT_NEW);
   assert(!strcmp(row.label,"Home Menu shortcut"));
   assert(!strcmp(row.value,">") && row.accent_value==R15_VALUE_NEW);
  } else {
   assert(found>=0 && test_state.rows[found].row.kind==BB_ROW_ACTION);
   r15_row_view row=settings_screen_row(&test_state,found);
   assert(!strcmp(row.value,">") && row.accent_value==R15_VALUE_NEW);
   for(int i=0;level(&test_state)->selected!=found;i++) {
    assert(i<test_state.count);
    assert(key(KEY_DOWN,"shortcut-focus"));
   }
   assert(key(KEY_A,"open-shortcut"));
   assert(shortcut_opens==1);
   assert(test_state.depth==1 && level(&test_state)->selected==found);
   assert(!strcmp(test_state.rows[found].row.label,"Home Menu shortcut"));
   assert(!key(KEY_B,"back-to-shelf"));
  }
  system_open(&test_state,NULL);
  free(test_state.rows);state_ptr=NULL;
 }
}
