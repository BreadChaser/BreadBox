/* PS1 single X/Y shortcuts live in the separate shared controls profile.
 * A physical edit supersedes one without rewriting that second file. Keep
 * the two override bits in the same snapshot as both map_* values. */
#if defined(__3DS__) || defined(TEST_BUTTON_WRAPPERS)
static unsigned hidden_singles BB_LATE_BSS;
BB_MENU_CODE void config_open_control_hotkeys(const char *key)
{
 input_buttons_open_hotkeys(key);
 unsigned singles=in_game?(unsigned)gamecfg_int("map_singles",0):map_singles;
 hidden_singles=0;
 bb_profile *p=&bb_active_controls.profile;
 for(int h=BB_CONTROL_PAUSE;h<BB_CONTROL_TOUCH;h++) {
  int combo=p->value[h];
  if(combo!=1 && combo!=2)continue;
  unsigned bit=1u<<(combo+1);
  bool local=!in_game || (p->overrides&(1u<<h));
  if(((local?0:map_singles)|singles)&bit) {
   hidden_singles|=(unsigned)combo<<(2*(h-BB_CONTROL_PAUSE));
   p->value[h]=0;
  }
 }
}
unsigned config_hidden_singles(unsigned clear){return hidden_singles&=~clear;}
#endif

BB_MENU_CODE BB_COLD_SIZE bool config_commit_maps(unsigned slots,const int *actions,unsigned singles,control_transaction transaction)
{
 static const control_writer writer BB_MENU_DATA={
  &in_game,default_maps,&default_touch_stick,&g_cfg.touch_stick,&map_singles,&pending_restore,
  &pending_maps,input_map_raw,input_map_factory,gamecfg_int,input_map_set,user_forget,
  bb_save_settle,config_save_sync,gamecfg_commit_maps,
#if defined(__3DS__) || defined(TEST_BUTTON_WRAPPERS)
  config_open_control_hotkeys,config_game_key
#else
  NULL,NULL
#endif
 };
 return config_writable() && transaction && transaction(&writer,slots,actions,singles);
}

// Store only differences, so untouched controls continue to inherit globals.
void config_controls_save(void)
{
	if (!in_game) { config_save(); return; }
	gamecfg_unset("touch_controls"); // replaced by independent slot bindings
	gamecfg_unset("map_TOUCH_SELECT"); // obsolete: SELECT is a physical button
	for (int i = 0; i < INPUT_HOTKEY_N; i++) {
		const char *key = input_hotkey_key_name(i);
		if (input_hotkey_get(i) == default_hotkeys[i]) gamecfg_unset(key);
		else gamecfg_set(key, input_hotkey_combo_name(input_hotkey_get(i)));
	}
	for (int i = 0; i < INPUT_REMAP_N; i++) {
		char key[32];
		snprintf(key, sizeof(key), "map_%s", input_map_key_name(i));
		if (input_map_raw(i) == default_maps[i]) gamecfg_unset(key);
		else gamecfg_set_int(key, input_map_raw(i));
	}
	if (g_cfg.touch_stick == default_touch_stick) gamecfg_unset("touch_stick");
	else gamecfg_set_int("touch_stick", g_cfg.touch_stick);
}

void config_controls_defaults(void)
{
	if (in_game) {
		for (int i = 0; i < INPUT_REMAP_N; i++) input_map_set(i, default_maps[i]);
		for (int i = 0; i < INPUT_HOTKEY_N; i++) input_hotkey_set(i, default_hotkeys[i]);
		g_cfg.touch_stick = default_touch_stick;

	} else {
		for (int i = 0; i < INPUT_REMAP_N; i++) { char key[64]; snprintf(key, sizeof(key), "map_%s", input_map_key_name(i)); user_forget(key); }
		for (int i = 0; i < INPUT_HOTKEY_N; i++) user_forget(input_hotkey_key_name(i));
		user_forget("touch_stick");
		input_map_reset();
		g_cfg.touch_stick = -1;
	}
	config_controls_save();
	input_touch_reset();
}
