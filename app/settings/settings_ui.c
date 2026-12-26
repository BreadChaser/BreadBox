/* Settings: a list per page and a scope switch when opened from a game. A separate Systems submenu
 * accommodates additional systems. Adapters own the values; the shell owns
 * the pages, the shared card and the app's own rows.
 *
 *   Settings     Customize >  Systems >  Collection >  Updates >  About >
 *   Customize    Theme, Hands > (roomhands), FF keys, Rewind keys (New), Touch buttons (their side)
 *   Systems      one row per registered system with settings (bb_systems[])
 *   <system>     its rows under red section headings (L / R jump between them), then Advanced >
 *   Advanced     the system's Speed / Compatibility / Troubleshooting rows (bb_settings_row.advanced)
 *   Collection   Games folder, Import again from PSX3D
 *   About        Credits, How to install, Welcome (when the welcome tour is built in)
 * A game's own Settings (shelf or pause) opens straight on its system page, with This game selected. */
#include "settings_state.h"
static bool active,debug_capture,folders_requested,hands_preview;
static settings_state *state_ptr;
#ifdef BB_RETRO_SPEED
/* The profile already resolved the game folder. Keep controls on the profile
 * key and let the cartridge adapter supply the cheat database identity. */
BB_MENU_CODE BB_COLD_SIZE void bb_options_action(const bb_profile *profile,const char *system,
 const char *key,bb_options_cheats cheats,bool reset_controls)
{
 if(!bb_profile_writable(profile))return;
 bb_controls *bindings=&bb_active_controls;
 const bool running=state_ptr && state_ptr->context.running;
 if(!running){
  bool scoped=state_ptr && state_ptr->from_game;
  bool defaults=scoped && !state_ptr->context.game;
  if(defaults)profile=&state_ptr->held;
  bbp_game game={.system=system,.key=profile->game_path[0] && key && *key?key:NULL};
#if BB_PROGRESS_PATHS
  char folder[sizeof profile->game_path];
  if(bbp_new_state_base(profile->game_path)){
   size_t n=strrchr(profile->game_path,'/')-profile->game_path;
   memcpy(folder,profile->game_path,n);
   folder[n]=0;
   game.progress_dir=folder;
  }
#endif
  if(cheats){
   if(state_ptr && state_ptr->context.path && game.key)cheats(&game,state_ptr->context.path);
   return;
  }
  bindings=malloc(sizeof *bindings);
  if(!bindings){
#ifdef __3DS__
   sfx_play(SFX_ERROR);
#endif
   return;
  }
#if BB_PROGRESS_PATHS
  bb_controls_device_open_game(bindings,&game,false);
#else
  bb_controls_device_open(bindings,system,game.key,false);
#endif
  if(scoped){
   state_ptr->diagram=&bindings->profile;
   if(defaults)bb_profile_scope(state_ptr->diagram,&state_ptr->held_controls,true);
  }
 }
 if(reset_controls){
  /* Shared speed hotkeys are outside the profile, just as on GBA. */
  for(unsigned i=0;i<bindings->profile.count;i++)bb_profile_clear(&bindings->profile,i);
 } else bb_controls_ui(bindings,running);
 if(state_ptr)state_ptr->diagram=NULL;
 if(!running)free(bindings);
}
#endif
static void (*room_look_changed)(void) BB_LATE_BSS;
/* The welcome tour (welcome.h) defines it; About shows its row only when it is built in. True: the player pressed X
 * on the games card, so Settings closes for the games-folder picker, as its Games folder row does. */
extern bool bb_welcome_open(void) __attribute__((weak));
extern const bb_theme_pack *theme_pack_get(int index) __attribute__((weak));
extern const bb_theme_pack *theme_pack_active(void) __attribute__((weak));
extern int theme_pack_sd_font_count(void) __attribute__((weak));
extern const char *theme_pack_sd_font_name(int i) __attribute__((weak));
extern int theme_pack_sd_icons_count(void) __attribute__((weak));
extern const char *theme_pack_sd_icons_name(int i) __attribute__((weak));
extern bool theme_assets_load_preview(const bb_theme_pack *pack) __attribute__((weak));
extern void theme_assets_release_preview(void) __attribute__((weak));
extern bool theme_assets_sync_active(void) __attribute__((weak));
extern void theme_assets_notify_theme_change(void) __attribute__((weak));
#ifdef __3DS__
extern bool theme_picker_has_preview(void);
#endif
static settings_level *level(settings_state *s){return &s->levels[s->depth-1];}
/* A value row with 4 or more choices opens a picker on A (">" after its value); with fewer it changes in place. */
static bool row_picker(const bb_settings_row *r){return r->kind==BB_ROW_VALUE && (r->choices || r->option_count>=PICKER_MIN_CHOICES);}
static bool row_in_place(const bb_settings_row *r){return r->kind==BB_ROW_VALUE && !row_picker(r);}
static const char *primary_label(const bb_settings_row *r){return !r || r->read_only?NULL:row_in_place(r)?"Change":"Open";}
static const char *shown_value(const settings_cached_row *c){return c->shown[0]?c->shown:c->row.value;}
__attribute__((section(".bb_menu.text.settings_source_name"))) const char *bb_settings_source_name(bb_setting_source source)
{
 switch(source){case BB_SOURCE_SYSTEM:return "System";case BB_SOURCE_RECOMMENDED:return "Recommended";
 case BB_SOURCE_CHANGED:return "Changed";case BB_SOURCE_ALL:return "All systems";default:return "";}
}
/* A shared buffer is safe because the card draws each row immediately.
 * Keep both ends. The ordinal tells apart clipped names and missing glyphs. */
static BB_MENU_CODE const char *compact_choice(const char *name,int ordinal,char *out,size_t cap)
{
 enum { PREFIX=6, SUFFIX=9 };
 size_t n=strlen(name),end=n;
 bool ascii=true;
 for(size_t i=0;i<n;i++)if((unsigned char)name[i]>=128)ascii=false;
 if(n<=PICKER_SHORT_NAME && ascii)return name;
 if(!ordinal && n<=PICKER_SHORT_NAME)return name;
 if(n<=PICKER_SHORT_NAME){snprintf(out,cap,"%d %s",ordinal,name);return out;}
 for(int i=0;i<SUFFIX && end;i++)end=ui_fit_utf8_floor(name,end-1);
 size_t prefix=ui_fit_utf8_floor(name,PREFIX);
 if(prefix>=end && !ordinal)return name;
 if(prefix>=end)snprintf(out,cap,"%d %s",ordinal,name);
 else if(ordinal)snprintf(out,cap,"%d %.*s..%s",ordinal,(int)prefix,name,name+end);
 else snprintf(out,cap,"%.*s..%s",(int)prefix,name,name+end);
 return out;
}
static __attribute__((noinline,section(".bb_menu.text.settings_cache_row"))) __attribute__((optimize("Os"))) void cache_row(settings_state *s,int at,bb_settings_row row)
{
 if(s->from_game && !s->context.game && row.kind==BB_ROW_VALUE){
  bool changed=(row.id==APP_AUTO_DIM && s->game_dim) ||
   (!s->ops && row.id>=0 && row.id<BB_PROFILE_MAX && (s->held.overrides&(1u<<row.id)));
  for(int i=0;i<s->sources;i++)if(s->source_ids[i]==row.id){
   if(s->source_kinds[i]==BB_SOURCE_RECOMMENDED)row.tag_note="Source: Recommended";
   else changed=true;
  }
  if(changed)row.tag_note="Source: This game";
 }
 settings_cached_row *r=&s->rows[at];r->row=row;
 /* whole UTF-8 characters only: a long multibyte folder name is never cut inside a character */
 ui_copy_text(r->label,sizeof(r->label),row.label?row.label:"");r->row.label=r->label;
 char *value=row.id==APP_FOLDER?s->folder_value:r->value;
 size_t value_cap=row.id==APP_FOLDER?sizeof(s->folder_value):sizeof(r->value);
 ui_copy_text(value,value_cap,row.value?row.value:"");r->row.value=value;
 r->shown[0]=0;
 if(row_picker(&r->row)){
  char short_name[96];
  const char *shown=row.choices?compact_choice(value,0,short_name,sizeof(short_name)):value;
  ui_copy_text(r->shown,sizeof(r->shown)-PICKER_MARK,shown);strcat(r->shown," >");
 }
 ui_copy_text(r->section,sizeof(r->section),row.section?row.section:"");r->row.section=r->section;
 ui_copy_text(r->notice,sizeof(r->notice),row.notice?row.notice:"");r->row.notice=r->notice;
}
static void append(settings_state *s,bb_settings_row row)
{
 if(s->count<SETTINGS_ROWS)cache_row(s,s->count++,row);
}
static void heading(settings_state *s,const char *name)
{append(s,(bb_settings_row){.id=-s->count-1,.label=name,.section=name,.kind=BB_ROW_HEADING});}
static void page_row(settings_state *s,int id,const char *label,const char *desc_key)
{append(s,(bb_settings_row){.id=id,.label=label,.value=">",.desc_key=desc_key,.no_description=desc_key==NULL,.kind=BB_ROW_ACTION});}
static const char *hotkey_notice(int slot,char *text,size_t cap)
{
 const char *exception=bb_settings_hotkey_exception(slot);if(!exception)return NULL;
 snprintf(text,cap,"All systems · Game exception: %s",exception);return text;
}
static BB_MENU_CODE int effective_rail_side(void)
{
 int pref=config_rail_side();
 if(pref==0 || pref==1)return pref;
 const bb_theme_pack *pack=theme_pack_active?theme_pack_active():NULL;
 return pack && pack->bottom.rail_side_default==BB_THEME_RAIL_RIGHT?1:0;
}
/* A Button style / Font override changed: the theme's art and font reload at once. */
static BB_MENU_CODE void reload_theme_assets(void)
{
 if(theme_assets_notify_theme_change)theme_assets_notify_theme_change();
 if(theme_assets_sync_active)theme_assets_sync_active();
}
/* Customize > Icons / Font: one list each: Theme, the built-ins, then what the player dropped on the SD card
 * (Icons/<pack>/, Fonts/<name>.bcfnt). Entry i's label, and its saved id in id. */
static BB_MENU_CODE int choice_builtin(bool font){return font?1+BB_CUSTOMIZE_FONT_BUILTIN:3;}
static BB_MENU_CODE int choice_count(bool font)
{
 int sd=font?(theme_pack_sd_font_count?theme_pack_sd_font_count():0):(theme_pack_sd_icons_count?theme_pack_sd_icons_count():0);
 return choice_builtin(font)+sd;
}
static BB_MENU_CODE const char *choice_at(bool font,int i,char id[BB_CUSTOMIZE_ID_MAX])
{
 static const char *const icon_id[]={"","hand","clean"},*const icon_label[]={"Theme","Hand-drawn","Clean"};
 int built=choice_builtin(font);
 id[0]=0;
 if(i>=built) {
  const char *name=font?theme_pack_sd_font_name(i-built):theme_pack_sd_icons_name(i-built);
  snprintf(id,BB_CUSTOMIZE_ID_MAX,"sd:%s",name?name:"");return name?name:"";
 }
 if(font)snprintf(id,BB_CUSTOMIZE_ID_MAX,"%s",i?bb_customize_fonts[i-1].id:"");
 else snprintf(id,BB_CUSTOMIZE_ID_MAX,"%s",icon_id[i]);
 return font?(i?bb_customize_fonts[i-1].label:"Theme"):icon_label[i];
}
/* The list position of the saved id: Theme (0) when it is not in the list (an SD file taken out since). */
static BB_MENU_CODE int choice_index(bool font,const char *saved)
{
 char id[BB_CUSTOMIZE_ID_MAX];
 for(int i=0,n=choice_count(font);i<n;i++){choice_at(font,i,id);if(!strcmp(id,saved))return i;}
 return 0;
}
static BB_MENU_CODE const char *choice_value(bool font)
{return choice_at(font,choice_index(font,font?config_ui_font_id():config_icon_pack_id()),(char[BB_CUSTOMIZE_ID_MAX]){0});}
static BB_MENU_CODE void choice_set(bool font,int i)
{
 char id[BB_CUSTOMIZE_ID_MAX];choice_at(font,i,id);
 if(font)config_ui_font_set_id(id);else config_icon_pack_set_id(id);
 reload_theme_assets();
}
static BB_MENU_CODE void choice_step(bool font,int direction)
{
 int n=choice_count(font);
 choice_set(font,(choice_index(font,font?config_ui_font_id():config_icon_pack_id())+n+(direction<0?-1:1))%n);
}
static BB_MENU_CODE int cycle_pref(int pref,int direction,int choices)
{
 int idx=(pref+1+(direction<0?-1:1)+choices+1)%(choices+1);   /* -1 Theme, then 0..choices-1: wraps both ways */
 return idx-1;
}
static BB_MENU_CODE int effective_rail_labels(void)
{
 int pref=config_rail_labels();
 if(pref==0 || pref==1)return pref;
 const bb_theme_pack *pack=theme_pack_active?theme_pack_active():NULL;
 return pack?(pack->bottom.rail_labels_default?1:0):1;
}
static BB_MENU_CODE const char *auto_dim_value(const bb_system_t *sys)
{
 int pref=config_auto_dim();
 if(pref==0)return "Off";
 if(pref==1)return "On";
 if(!sys)return "Auto";
 return sys->auto_dim_off?"Auto (Off)":"Auto (On)";
}
/* Customize > Hotkeys: the button pairs this console can hold, off first (the app's own list, input_hotkey_combo_name). */
static BB_MENU_CODE int hotkey_choices(int combos[PICKER_STEPS])
{
 int n=0;
 for(int c=0;c<PICKER_STEPS;c++){
  const char *name=input_hotkey_combo_name(c);
  if(c && !strcmp(name,"off"))break;
  if(!g_new3ds && (strstr(name,"ZL") || strstr(name,"ZR")))continue;   /* no ZL / ZR on the Old 3DS */
  combos[n++]=c;
 }
 return n;
}
static const char *const papers[]={"Theme","Notebook","Blue grid","Black sketchbook","Green ledger"};
static BB_MENU_CODE void customize_rows(settings_state *s)
{
 append(s,(bb_settings_row){.id=APP_THEME,.label="Theme",.value=theme()->name,.desc_key="app.theme",.kind=BB_ROW_VALUE,.option_count=(uint8_t)theme_count()});
 append(s,(bb_settings_row){.id=APP_PAPER,.label="Paper",.value=papers[config_paper_style()+1],
  .desc_key="app.paper",.kind=BB_ROW_VALUE,.source=BB_SOURCE_ALL,.can_clear=true,.option_count=BB_THEME_PAPER_PREF_COUNT+1});
 if(room_show_hands)page_row(s,APP_HANDS,"Hands","app.hands");
 static const char *const keys[INPUT_HOTKEY_N]={"FF keys","Rewind keys"};
 for(int h=0;h<INPUT_HOTKEY_N;h++) {
  if(h && !g_new3ds)continue;   /* rewinding needs the New 3DS's memory */
  char combo[32],notice[160];int combos[PICKER_STEPS];
  append(s,(bb_settings_row){.id=APP_HOTKEY+h,.label=keys[h],.value=ui_keys_text(input_hotkey_combo_name(bb_settings_hotkey_get(h)),combo,sizeof(combo)),
   .desc_key=h?"app.rewind_keys":"app.ff_keys",.notice=hotkey_notice(h,notice,sizeof(notice)),.kind=BB_ROW_VALUE,.source=BB_SOURCE_ALL,.can_clear=true,
   .option_count=(uint8_t)hotkey_choices(combos)});
 }
 append(s,(bb_settings_row){.id=APP_SIDE,.label="Touch buttons",.value=effective_rail_side()?"Right side":"Left side",
  .desc_key="app.touch_buttons",.kind=BB_ROW_VALUE,.source=BB_SOURCE_ALL,.can_clear=true});
 append(s,(bb_settings_row){.id=APP_RAIL_LABELS,.label="Button labels",.value=effective_rail_labels()?"On":"Off",
  .desc_key="app.button_labels",.kind=BB_ROW_VALUE,.source=BB_SOURCE_ALL,.can_clear=true});
 {int bs=config_button_style();
 append(s,(bb_settings_row){.id=APP_BTN_STYLE,.label="Button style",.value=bs<0?"Theme":bs?"Clean":"Hand-drawn",
  .desc_key="app.button_style",.kind=BB_ROW_VALUE,.source=BB_SOURCE_ALL,.can_clear=true});}
 /* A name the player gave a pack or font gets the generic description (app.icons.custom / app.font.custom). */
 append(s,(bb_settings_row){.id=APP_ICONS,.label="Icons",.value=choice_value(false),
  .desc_key=bb_customize_sd_name(config_icon_pack_id())?"app.icons.custom":"app.icons",.kind=BB_ROW_VALUE,.source=BB_SOURCE_ALL,.can_clear=true,
  .option_count=(uint8_t)choice_count(false)});
 append(s,(bb_settings_row){.id=APP_UI_FONT,.label="Font",.value=choice_value(true),
  .desc_key=bb_customize_sd_name(config_ui_font_id())?"app.font.custom":"app.font",.kind=BB_ROW_VALUE,.source=BB_SOURCE_ALL,.can_clear=true,
  .option_count=(uint8_t)choice_count(true)});
 append(s,(bb_settings_row){.id=APP_AUTO_DIM,.label="Auto-dim bottom",.value=auto_dim_value(NULL),
  .desc_key="app.auto_dim",.kind=BB_ROW_VALUE,.source=BB_SOURCE_ALL,.can_clear=true});
 append(s,(bb_settings_row){.id=APP_AUDIO_BOOST,.label="Audio boost",.value=audio_boost_label(config_audio_boost()),
  .desc_key="app.audio_boost",.kind=BB_ROW_VALUE,.source=BB_SOURCE_ALL,.can_clear=true,.option_count=AUDIO_BOOST_COUNT});
 page_row(s,APP_DRAWINGS,doodle_clear_all_label(),doodle_clear_all_desc_key());
}
/* The row cache owns the section text even when an adapter reuses a buffer. */
static void section_row(settings_state *s,bb_settings_row row)
{
 if(row.section && *row.section && (!s->count || strcmp(s->rows[s->count-1].section,row.section)))
  heading(s,row.section);
 append(s,row);
}
static void system_rows(settings_state *s,bool advanced)
{
 bool more=false;
 for(unsigned i=0,n=s->ops->count();i<n;i++) {
  bb_settings_row row;if(!s->ops->read(i,&row))continue;
  assert(row.id>=0 && row.id<APP_CUSTOMIZE);
  if(row.advanced!=advanced){more|=row.advanced;continue;}
  section_row(s,row);
 }
 if(more)heading(s,"More");
 if(more)page_row(s,APP_ADVANCED,"Advanced","app.advanced");
}
/* A registered system without a model adapter: its descriptor rows (a new system appears by itself). */
static void descriptor_rows(settings_state *s,const bb_system_t *sys)
{
#ifdef BB_DESCRIPTOR_GAME_ROWS
 const unsigned hidden = s->context.game ? 0 : BB_SET_GAME_ONLY;
#else
 const unsigned hidden = BB_SET_GAME_ONLY;
#endif
 /* Group by category without changing the profile indices used by the core. */
 for(unsigned category=BB_CAT_DISPLAY;category<=BB_CAT_ADVANCED;category++)
 for(unsigned i=0;sys && i<sys->nsettings;i++) {
  const bb_setting_desc *d=&sys->settings[i];
  if(d->category!=category || (d->kind==BB_SET_ACTION &&
     (s->context.running || (category==BB_CAT_CHEATS && !s->context.game))))continue;
  int v=sys->setting_value?sys->setting_value(i):0;
  if(!(d->models&(g_new3ds?BB_MODEL_NEW:BB_MODEL_OLD)) || (d->flags&hidden) || v<0)continue;   /* v<0: not for this game */
  const char *value=d->kind==BB_SET_TOGGLE?(v?"On":"Off"):d->values && v>=0 && (unsigned)v<d->nvalues?d->values[v]:"";
#ifdef BB_RETRO_SPEED
  if(d->kind==BB_SET_ACTION)value=">";   /* a page, like the other pages' rows */
#endif
  const char *section=category==BB_CAT_DISPLAY?"Picture":
   category==BB_CAT_CONTROLS?"Controls":category==BB_CAT_PERFORMANCE?"Speed":
   category==BB_CAT_SAVES?"Saves":category==BB_CAT_CHEATS?"Cheats":"Compatibility";
  section_row(s,(bb_settings_row){.id=(int)i,.section=section,.label=d->label,.value=value,.desc_key=d->desc_key,.kind=d->kind==BB_SET_ACTION?BB_ROW_ACTION:BB_ROW_VALUE,.source=d->kind==BB_SET_ACTION?BB_SOURCE_NONE:BB_SOURCE_SYSTEM,.can_clear=d->kind!=BB_SET_ACTION && sys->setting_clear!=NULL,
   .option_count=d->kind==BB_SET_ACTION || d->kind==BB_SET_TOGGLE || !d->values?0:d->nvalues});
 }
}
static bool has_settings(const bb_system_t *sys){return sys->settings_model || sys->nsettings;}
/* A system's row on the Systems page: its name, or its short name where the name would be cut. */
static const char *system_label(const bb_system_t *sys)
{
 ui_card_row_t r={.label=sys->name,.value=">"};
 return ui_card_row_cut(&r) && sys->short_name?sys->short_name:sys->name;
}
BB_MENU_CODE static const char *row_tag_text(const bb_settings_row *r,char *out,size_t cap);
BB_MENU_CODE static int desc_max_lines(const char *key);
static __attribute__((noinline,section(".bb_menu.text.setup_collection_rows")))
void collection_rows(settings_state *s)
{
  char folder[PATH_LEN];snprintf(folder,sizeof(folder),"%s",g_cfg.games_dir);
  size_t len=strlen(folder);while(len>1 && folder[len-1]=='/')folder[--len]=0;
  append(s,(bb_settings_row){.id=APP_FOLDER,.label="Games folder",.value=*folder?folder:"None",.desc_key="app.folder",.kind=BB_ROW_ACTION});
  page_row(s,APP_BACKGROUND_WORK,"Background work",NULL);
  page_row(s,APP_IMPORT,"Import again from PSX3D","app.import");
}
#if R15_SAVE_SLOTS
/* Host builds can exercise Settings without the Save Slots screen or its worker. */
#pragma weak bb_save_slots_label
#pragma weak bb_save_slots_open
#pragma weak bb_save_slots_row
#pragma weak bb_save_slots_active
#endif
#if R15_SAVE_SLOTS
static BB_MENU_CODE void settings_save_slots_value(settings_state *s)
{
 int i=s->count && s->rows[0].row.id==APP_BOX_ART;
 if(i>=s->count || s->rows[i].row.id!=APP_SAVE_SLOTS)return;
 settings_cached_row *row=&s->rows[i];
 int slot=bb_save_slots_active(level(s)->system,s->context.path,s->context.key,NULL);
 row->row.value=bb_save_slots_row(row->value,sizeof(row->value),slot).value;
}
#endif
static BB_MENU_CODE void list_game_actions(settings_state *s)
{
 if(level(s)->page!=PAGE_SYSTEM || !s->context.game || s->context.running || theme_is_room())return;
#if R15_SAVE_SLOTS
 if(bb_save_slots_open && R15_SLOTS_EARLIER(level(s)->system))
  page_row(s,APP_SAVE_SLOTS,bb_save_slots_label,NULL);
#endif
 if(bb_forwarder_ui_open)page_row(s,APP_FORWARDER,bb_forwarder_shortcut_row(BB_CARD_SHORTCUT_NEW).label,NULL);
}
#ifdef __3DS__
static const char *art_title(void);
static void art_rows(settings_state *);
#endif
static BB_MENU_CODE void build_rows(settings_state *s)
{
 s->count=0;settings_level *l=level(s);
 switch(l->page) {
 case PAGE_TOP:
  page_row(s,APP_CUSTOMIZE,"Customize","app.customize");
  page_row(s,APP_SYSTEMS,"Systems","app.systems");
  page_row(s,APP_COLLECTION,"Collection","app.collection");
  page_row(s,APP_UPDATES,"Updates","app.updates");
  page_row(s,APP_ABOUT,"About","app.about");
  break;
 case PAGE_CUSTOMIZE:customize_rows(s);break;
 case PAGE_HANDS:
  append(s,(bb_settings_row){.id=APP_SKIN,.label="Skin tone",.value=hand_skin_name[g_cfg.hand_skin],.no_description=true,.kind=BB_ROW_VALUE,.option_count=HAND_SKINS});
  append(s,(bb_settings_row){.id=APP_GLOVES,.label="Gloves",.value=hand_glove_name[g_cfg.hand_glove],.no_description=true,.kind=BB_ROW_VALUE,.option_count=HAND_GLOVES});
  break;
 case PAGE_SYSTEMS:
  for(unsigned i=0;i<bb_system_count;i++)if(has_settings(bb_systems[i]))page_row(s,APP_SYSTEM+(int)i,system_label(bb_systems[i]),"app.system");
  break;
 case PAGE_SYSTEM:case PAGE_ADVANCED:
#ifdef __3DS__
  if(l->page==PAGE_SYSTEM && s->context.game && s->art)
   append(s,(bb_settings_row){.id=APP_BOX_ART,.kind=BB_ROW_ACTION,.label=art_title(),
    .value=art_name(s->art,0,s->art->faces[0].current),.no_description=true});
#endif
  list_game_actions(s);
#if BB_PROGRESS_PATHS
  if(!s->recovery_only)
#endif
  {if(s->ops)system_rows(s,l->page==PAGE_ADVANCED);else descriptor_rows(s,l->system);}
  if(l->page==PAGE_SYSTEM && s->context.running && s->count>0){
   heading(s,"Sound");
   append(s,(bb_settings_row){.id=APP_AUDIO_BOOST,.label="Audio boost",.value=audio_boost_label(config_audio_boost()),
    .desc_key="app.audio_boost",.kind=BB_ROW_VALUE,.source=BB_SOURCE_ALL,.can_clear=true,.option_count=AUDIO_BOOST_COUNT});
  }
  if(l->page==PAGE_SYSTEM && s->count && s->ops_system && (!s->from_game || scope_available(s)) && (l->system->dim_preference || s->context.running)){
   int pref=l->system->dim_preference?l->system->dim_preference(BB_DIM_READ):BB_DIM_AUTO;
   heading(s,"Screen");
   append(s,(bb_settings_row){.id=APP_AUTO_DIM,.label="Auto-dim bottom",
    .value=!l->system->dim_preference?auto_dim_value(l->system):pref==BB_DIM_ON?"On":pref==BB_DIM_OFF?"Off":config_auto_dim()<0?auto_dim_value(l->system):config_auto_dim()?"Auto (On)":"Auto (Off)",
    .desc_key="app.auto_dim",.describe_long_value=true,.kind=BB_ROW_VALUE,.source=l->system->dim_preference?BB_SOURCE_SYSTEM:BB_SOURCE_ALL,.can_clear=true});
  }
#if BB_PROGRESS_PATHS
  /* a game's own page before play: its Earlier saves (one entry, bbp_earlier_saves; the row's place is not final) */
  if(l->page==PAGE_SYSTEM && s->context.game && !s->context.running && l->system && l->system->shell &&
     l->system->shell->earlier_saves)
   page_row(s,APP_EARLIER,Q_EARLIER_TITLE,NULL);
#endif
  break;
 case PAGE_COLLECTION: collection_rows(s);break;
#ifdef __3DS__
 case PAGE_BOX_ART:art_rows(s);break;
#endif
 case PAGE_ABOUT:
  page_row(s,APP_CREDITS,"Credits","app.credits");
  page_row(s,APP_INSTALL,"How to install",NULL);
  if(bb_welcome_open)page_row(s,APP_WELCOME,"Welcome","app.welcome");
  break;
 default:break;
 }
 /* the box reserves the height of this page's longest description, so the picture above never moves between rows */
 if(!s->reserve_stale && s->reserve_count==s->count)goto reserved;
 s->reserve_stale=false;s->reserve_count=s->count;
 s->desc_lines=s->desc_typed=s->desc_note=0;
 for(int i=0;i<s->count;i++){
  char text[UI_SETTINGS_DESC_CAP];const bb_settings_row *r=&s->rows[i].row;
  if(row_tag_text(r,text,sizeof(text))){int n=r->choices?UI_DESC_LINES:desc_max_lines(r->desc_key);if(n>s->desc_lines)s->desc_lines=n;if(r->tag_note)s->desc_typed=1;if(r->desc_key && bb_text_cost_any(r->desc_key,g_new3ds))s->desc_note=1;}
 }
 reserved:
 if(l->selected>=s->count)l->selected=s->count?s->count-1:0;
 while(l->selected<s->count-1 && s->rows[l->selected].row.kind==BB_ROW_HEADING)l->selected++;
}
#include "scope.inc"
static int memory_slot(const settings_level *l)
{
 if(l->page!=PAGE_SYSTEM || !l->system)return l->page;
 for(unsigned i=0;i<bb_system_count;i++)if(bb_systems[i]==l->system)return PAGE_COUNT+(int)i;
 return l->page;
}
static __attribute__((noinline,section(".bb_menu.text.settings_open_adapter")))
bool open_adapter(settings_state *s,const bb_system_t *sys)
{
 if(!bb_settings_visible())return false;
 if(sys->settings_model){
  s->context.scope_switch=&s->switch_model;
  if(!sys->settings_model->open(&s->context))return false;
  s->ops=sys->settings_model;
 }
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 else if(sys->shell && sys->shell->settings_route){
  if(!sys->shell->settings_route(s->context.path,s->context.game?s->context.key:NULL,s->context.running))
   return false;
 }
#endif
 /* A running descriptor system already owns the game profile. Opening with a
  * missing key here would redirect changes to the system defaults. */
 else if(!s->context.running && sys->settings_open)sys->settings_open(s->context.game?s->context.key:NULL);
 s->ops_system=sys;
 return true;
}

/* Opens or closes the system model as the stack enters or leaves a system's pages. */
static bool system_open(settings_state *s,const bb_system_t *sys)
{
 if(s->ops_system==sys)return true;
 if(s->ops && s->ops->close)s->ops->close();
 s->ops=NULL;s->switch_model=NULL;
 s->ops_system=NULL;
 return !sys || open_adapter(s,sys);
}
static __attribute__((noinline,section(".bb_menu.text.settings_open_page")))
bool open_page(settings_state *s, settings_page page,const bb_system_t *sys)
{
#if BB_PROGRESS_PATHS
 bool opened=!(page==PAGE_SYSTEM || page==PAGE_ADVANCED) || system_open(s,sys);
 /* a game whose progress cannot be routed still opens its page, for its way out only: Earlier saves */
 bool recovery=!opened && page==PAGE_SYSTEM && s->context.game && !s->context.running && sys && sys->shell &&
  sys->shell->earlier_saves;
 if(!opened && !recovery)return false;
 if(page==PAGE_SYSTEM || page==PAGE_ADVANCED)s->recovery_only=recovery;
#else
 if((page==PAGE_SYSTEM || page==PAGE_ADVANCED) && !system_open(s,sys))return false;
#endif
 return bb_settings_visible();
}
static bool push(settings_state *s,settings_page page,const bb_system_t *sys)
{
 if(s->depth>=SETTINGS_DEPTH)return false;
 if(page==PAGE_ADVANCED)sys=level(s)->system;
 if(!open_page(s,page,sys))return false;
 if(s->depth)s->remembered[memory_slot(level(s))]=level(s)->selected+1;
 settings_level *l=&s->levels[s->depth++];
 *l=(settings_level){.page=page,.system=sys};s->list=(flist_t){0};s->reserve_stale=true;
 int slot=memory_slot(l);l->selected=s->remembered[slot]?s->remembered[slot]-1:0;
 hands_preview=page==PAGE_HANDS;
 s->value_page=0;s->page_time=0;
 build_rows(s);return true;
}
/* B: one level up. False at the root (Settings closes). */
static bool pop(settings_state *s)
{
 if(s->depth<=1)return false;
 s->remembered[memory_slot(level(s))]=level(s)->selected+1;
 s->depth--;s->list=(flist_t){0};s->reserve_stale=true;
 if(level(s)->page!=PAGE_SYSTEM && level(s)->page!=PAGE_ADVANCED)system_open(s,NULL);
 if(!bb_settings_visible())return false;
 hands_preview=level(s)->page==PAGE_HANDS;s->value_page=0;
 build_rows(s);return true;
}
static const char *page_title(const settings_state *s)
{
 const settings_level *l=&s->levels[s->depth-1];
 if(l->page==PAGE_SYSTEM)return s->context.game && s->depth==1?s->title:l->system?l->system->name:"";
 return page_titles[l->page];
}
/* The description a row's box shows on the top screen: the text of the row's key for its current value, else the
   row's general text; whole, and only if it fits the box (a row whose text does not fit has none: the host test names it). */
BB_MENU_CODE static const char *row_tag_text(const bb_settings_row *r,char *out,size_t cap)
{
 if(!r->desc_key || !*r->desc_key || r->kind==BB_ROW_HEADING || r->no_description)return NULL;
 const char *t=bb_text_value(r->desc_key,r->value);
 if(!t)t=bb_text(r->desc_key);
 if(!t)return NULL;
 /* Keep the full selected text on the paper slip even when the card
  * needs the abbreviated spelling. A very long name takes priority. */
 const char *full=NULL;
 if(state_ptr && state_ptr->picker && state_ptr->picker->options && state_ptr->pick_selected>=PICKER_FIRST_FILE)
  full=state_ptr->picker->options[state_ptr->pick_selected].label;
 else if(r->choices && r->value && strlen(r->value)>PICKER_SHORT_NAME)full=r->value;
 if(full){
  snprintf(out,cap,"%s\n%s",full,t);
  if(ui_desc_fits(out))return out;
  return full;
 }
 ui_fit_copy(out,cap,t,strlen(t));   /* whole UTF-8 characters */
 return ui_desc_fits(out)?out:NULL;
}
/* Lines the longest text of a row takes, over its general text and every value's own: the page reserves that much. */
BB_MENU_CODE static int desc_max_lines(const char *key)
{
 int most=0,cursor=0;
 for(const char *t=bb_text(key);t;t=bb_text_each(key,&cursor)) {
  char buf[UI_SETTINGS_DESC_CAP];ui_fit_copy(buf,sizeof(buf),t,strlen(t));
  if(ui_desc_fits(buf)){int n=ui_desc_lines(buf);if(n>most)most=n;}
 }
 return most;
}
static BB_MENU_CODE bool select_appearance(int index, menu_look_mode mode)
{
 bool was_room = theme_is_room();
 if (!menu_look_apply(index, mode)) {
  menu_look_room_notice();
  return false;
 }
 if (was_room != theme_is_room() && room_look_changed) room_look_changed();
 return true;
}

/* Y on the page that owns the scope: Customize (and Hands) = room preferences and the shared shortcuts;
   a system's pages = that system, or this game. Nowhere else. */
static bool reset_scope(const settings_state *s)
{
 settings_page p=s->levels[s->depth-1].page;
 return p==PAGE_CUSTOMIZE || p==PAGE_HANDS || ((p==PAGE_SYSTEM || p==PAGE_ADVANCED) &&
  (s->ops || (s->ops_system && s->ops_system->setting_clear)));
}
static __attribute__((noinline,section(".bb_menu.text.settings_reset_recovery")))
void reset_recovery(settings_state *s)
{
 if(ui_confirm_destructive("Use default settings?",
    "Keep your settings file and use defaults for this session, or set the file aside and start over.",
    "A  Start over","B  This session",s->context.running) && bb_settings_visible())
  s->ops->reset(BB_RESET_SCOPE);
}
__attribute__((optimize("Os"))) static void reset(settings_state *s)
{
 settings_page p=level(s)->page;bool app=p==PAGE_CUSTOMIZE || p==PAGE_HANDS;
 if(!app && s->ops && s->ops->reset_mode){
  bb_settings_reset_mode mode=s->ops->reset_mode();
  if(mode==BB_RESET_BLOCKED)return;
  if(mode==BB_RESET_RECOVER){
   reset_recovery(s);
   return;
  }
 }
 const char *name=app?"Reset Customize?":UI_RESET_SETTINGS_ASK;
 const char *scope=app?"The Day room, the default hands, fast-forward and rewind keys and bottom-screen buttons come back. Games and saves are kept."
  :s->context.game?"This game's own settings and controls are removed. Saves and postcards are kept."
  :"This system's settings and controls go back to the defaults. Saves and postcards are kept.";
 char text[768];
 if(app)snprintf(text,sizeof(text),"%s",scope);
 else snprintf(text,sizeof(text),"%s\n\n%s",s->context.game?s->title:level(s)->system->name,scope);
 if(!ui_confirm_destructive_action(name,text,"A  Reset",s->context.running) || !bb_settings_visible())return;
 if(app) {
  if (!select_appearance(theme_default(), MENU_LOOK_SELECT)) return;
  config_customize_defaults();
  reload_theme_assets();
  for(int i=0;i<INPUT_HOTKEY_N;i++)bb_settings_hotkey_default(i);
  input_touch_reset();
 } else if(s->ops)s->ops->reset(BB_RESET_SCOPE);
 else {
  const bb_system_t *sys=s->ops_system;
  /* Include mappings even while paused. Cheats are a separate file. */
  for(unsigned i=0;i<sys->nsettings;i++)
   if(sys->settings[i].category!=BB_CAT_CHEATS && (s->context.game || !(sys->settings[i].flags&BB_SET_GAME_ONLY)))sys->setting_clear(i);
 }
 if(!app && s->ops_system && (!s->from_game || scope_available(s)) && s->ops_system->dim_preference)s->ops_system->dim_preference(BB_DIM_CLEAR);
}
/* ---- The value picker: one loop for Paper, Font, Icons, Hands, the hotkeys and every system row of 4 or more choices ---- */
static BB_MENU_CODE int picker_bar(const value_picker *p,ui_button_t bar[PICKER_BAR_MAX])
{
 int n=0;
 bar[n++]=(ui_button_t){KEY_B,"Cancel",UI_ICON_BACK,false};
 bar[n++]=(ui_button_t){KEY_A,"Select",UI_ICON_CHECK,false};
 if(p->reset!=PICKER_NONE)bar[n++]=(ui_button_t){KEY_X,"Default",UI_ICON_RESET,false};
 return n;
}
/* One frame's keys: the card's move, the live preview of the lit choice, X for the default, then B / A. */
static BB_MENU_CODE int picker_keys(settings_state *s,u32 keys)
{
 const value_picker *p=s->picker;
 u32 k=ui_swap_keys(ui_card_input(&s->pick_list,p->count,&s->pick_selected,keys),UI_SWAP_MENU);
 if(k&KEY_B)return PICKER_CANCEL;
 if((k&KEY_X) && p->reset!=PICKER_NONE)s->pick_selected=p->reset;
 if(s->pick_selected!=s->pick_applied && p->preview){p->preview(s->pick_selected,p->ud);s->pick_applied=s->pick_selected;s->pick_previewed=true;}
 return k&KEY_A?PICKER_ACCEPT:PICKER_STAY;
}
static void settings_picker_present(settings_state *s);
/* Opens the picker on its saved choice; true when A kept a choice. B (or leaving Settings) puts the saved choice back. */
static BB_MENU_CODE bool value_pick(settings_state *s,value_picker *p)
{
 if(!bb_settings_visible() || p->count<=0)return false;
 s->picker=p;s->pick_list=(flist_t){0};s->pick_selected=s->pick_applied=p->current<0?0:p->current;s->pick_previewed=false;s->theme_picker=true;s->pick_lines=0;
 if(p->options)s->pick_lines=UI_DESC_LINES;
 else for(int i=0;p->key && i<p->count;i++){const char *key=p->desc_key && p->desc_key(i,p->ud)?p->desc_key(i,p->ud):p->key;int n=desc_max_lines(key);if(n>s->pick_lines)s->pick_lines=n;}
 ui_page_navigate(PAGE_THEME_OPEN);ui_swap_enter();
 int result=PICKER_STAY;
 while(bb_settings_turn() && result==PICKER_STAY) {
  if(dev_tick(false) || dev_ui_pending() || !bb_settings_visible())break;
  input_poll();
  u32 keys=input_keys_down();
#ifdef __3DS__
  ui_button_t bar[PICKER_BAR_MAX];
  keys=r15_bar_card_touch_max(bar,picker_bar(p,bar),false,p->count,&s->pick_selected,0,keys);
#endif
  result=picker_keys(s,keys);
#ifdef __3DS__
  if(result==PICKER_STAY && p->label==art_label){
   box_tick(s->art,&s->art_task,s->pick_selected);
   p->title=s->art_task.fn?box_loading():art_title();
  }
#endif
  ui_card_update(&s->pick_list,s->pick_selected,p->count);
  settings_picker_present(s);
 }
 bool kept=result==PICKER_ACCEPT;
 if(kept){
  if(p->commit)p->commit(s->pick_selected,p->ud);
  sfx_play(SFX_VALUE);
 } else if(s->pick_applied!=p->current || (s->pick_previewed && p->restore)){   /* B: the saved choice comes back (even a missing SD id after scrolling back to Theme) */
  if(p->restore)p->restore(p->ud);else if(p->preview)p->preview(p->current,p->ud);
 }
 s->picker=NULL;s->theme_picker=false;
 if(bb_settings_turn() && bb_settings_visible()){ui_page_navigate(PAGE_THEME_BACK);ui_swap_enter();}
 return kept && s->pick_selected!=p->current;
}
/* Customize: Paper, Font and Icons (live previews), Skin tone and Gloves (live in the room's hands). */
static BB_MENU_CODE const char *paper_label(int i,void *ud){(void)ud;return papers[i];}
static BB_MENU_CODE void paper_preview(int i,void *ud){(void)ud;config_paper_style_set(i-1);reload_theme_assets();}
static BB_MENU_CODE const char *audio_boost_label_cb(int i,void *ud){(void)ud;return audio_boost_label(i);}
static BB_MENU_CODE void audio_boost_preview(int i,void *ud){(void)ud;config_audio_boost_set(i);audio_boost_apply_ndsp(i);}
static BB_MENU_CODE void save_commit(int i,void *ud){(void)i;(void)ud;config_save();}
typedef struct {bool font;char saved[BB_CUSTOMIZE_ID_MAX];} choice_pick;
static BB_MENU_CODE const char *choice_label(int i,void *ud)
{
 char id[BB_CUSTOMIZE_ID_MAX];
 return choice_at(((choice_pick *)ud)->font,i,id);
}
static BB_MENU_CODE const char *choice_key(int i,void *ud)
{
 bool font=((choice_pick *)ud)->font;
 return i>=choice_builtin(font)?(font?"app.font.custom":"app.icons.custom"):NULL;   /* a name the player gave: the generic text */
}
static BB_MENU_CODE void choice_preview(int i,void *ud){choice_set(((choice_pick *)ud)->font,i);}
static BB_MENU_CODE void choice_restore(void *ud)   /* the saved id itself, even one whose file was taken off the card */
{
 choice_pick *c=ud;
 if(c->font)config_ui_font_set_id(c->saved);else config_icon_pack_set_id(c->saved);
 reload_theme_assets();
}
static BB_MENU_CODE const char *skin_label(int i,void *ud){(void)ud;return hand_skin_name[i];}
static BB_MENU_CODE void skin_preview(int i,void *ud){(void)ud;g_cfg.hand_skin=i;}
static BB_MENU_CODE const char *glove_label(int i,void *ud){(void)ud;return hand_glove_name[i];}
static BB_MENU_CODE void glove_preview(int i,void *ud){(void)ud;g_cfg.hand_glove=i;}
/* FF / Rewind keys: the app's button pairs; A steps the app's own cycle (it saves, and keeps a game's exception). */
typedef struct {int slot,count,combos[PICKER_STEPS];char text[PICKER_TEXT];} hotkey_pick;
static BB_MENU_CODE const char *hotkey_label(int i,void *ud)
{
 hotkey_pick *h=ud;
 return ui_keys_text(input_hotkey_combo_name(h->combos[i]),h->text,sizeof(h->text));
}
static BB_MENU_CODE void hotkey_commit(int i,void *ud)
{
 hotkey_pick *h=ud;
 for(int guard=0;guard<PICKER_STEPS && bb_settings_hotkey_get(h->slot)!=h->combos[i];guard++)bb_settings_hotkey_cycle(h->slot,1);
}
/* A system row of 4 or more choices: names from the adapter (or the descriptor), A steps the setting to the chosen one.
 * No live preview: stepping writes the game's own value, so B leaves the row exactly as it was. */
typedef struct {settings_state *s;int id,count,current;bb_setting_list list;} system_pick;
static BB_MENU_CODE const char *system_choice_label(int i,void *ud){system_pick *p=ud;
 if(p->list.items){
  const char *name=p->list.items[i].label;
  return i<PICKER_FIRST_FILE?name:compact_choice(name,i-PICKER_FIRST_FILE+1,p->s->pick_name,sizeof(p->s->pick_name));
 }
 if(p->s->ops)return p->s->ops->option_name(p->id,(unsigned)i);
 return level(p->s)->system->settings[p->id].values[i];}
static BB_MENU_CODE void system_commit(int to,void *ud)
{
 system_pick *p=ud;settings_state *s=p->s;
 if(p->list.items){if(p->list.apply)p->list.apply(p->list.items[to].value);return;}
 const bb_system_t *sys=level(s)->system;
 int forward=(to-p->current+p->count)%p->count,dir=forward*2<=p->count?1:-1,steps=dir>0?forward:p->count-forward;
 for(int i=0;i<steps && bb_settings_visible();i++){
  if(s->ops)s->ops->change(p->id,dir);
  else if(sys && sys->setting_change)sys->setting_change(p->id,dir);
 }
}
static void settings_backdrop(void *);
#ifdef __3DS__
typedef struct {const bb_settings_row *row;bb_setting_list *list;} choice_read;
static BB_MENU_CODE void read_options(void *arg)
{
 choice_read *read=arg;
 read->row->choices(read->list);
}
#endif
/* The choices of a system row, from its adapter (option_name) or its descriptor (values); false when they cannot be named. */
static BB_MENU_CODE bool system_choices(settings_state *s,const bb_settings_row *r,system_pick *sp)
{
 const bb_system_t *sys=level(s)->system;
 *sp=(system_pick){.s=s,.id=r->id,.current=-1};
 if(r->choices){
#ifdef __3DS__
  choice_read read={r,&sp->list};
  bb_later_task task={.fn=read_options,.arg=&read};
  bb_settings_watch_read(&sp->list.stop);
  bb_later_do_first(&task);
  bool leave=false;
  while(!bb_later_done(&task)){
   bool active=bb_settings_turn();
   if(active){dev_tick_keys();input_poll();}
   leave=bb_settings_read_stop(&sp->list,active,active && (input_keys_down()&KEY_B));
   if(leave){bb_later_finish(&task);break;}
   ui_menu_read_frame(r->label,settings_backdrop,s);
  }
  bb_settings_watch_read(NULL);
  if(leave){free(sp->list.items);return false;}
#else
  r->choices(&sp->list);
#endif
  sp->count=sp->list.count;sp->current=sp->list.current;
  return sp->count>0;
 }
 for(int i=0;i<r->option_count;i++){
  const char *name=NULL;
  if(s->ops)name=s->ops->option_name?s->ops->option_name(r->id,(unsigned)i):NULL;
  else if(sys && (unsigned)r->id<sys->nsettings && sys->settings[r->id].values)name=sys->settings[r->id].values[i];
  if(!name)return false;
  if(r->value && !strcmp(r->value,name))sp->current=i;
  sp->count++;
 }

 return sp->current>=0;
}
static void appearance(settings_state *s);
/* A on a row of 4 or more choices: its picker. False when the row has none (it changes in place); true once it was shown. */
static BB_MENU_CODE bool open_picker(settings_state *s,bb_settings_row *r)
{
 value_picker p={.title=r->label,.count=r->option_count,.reset=PICKER_NONE,.key=r->desc_key};
 choice_pick choice;
 union {system_pick sys;hotkey_pick hotkey;} *room=NULL;
 if(r->id==APP_THEME){appearance(s);return true;}
 if(r->id==APP_PAPER){p.current=config_paper_style()+1;p.reset=0;p.label=paper_label;p.preview=paper_preview;p.commit=save_commit;}
 else if(r->id==APP_AUDIO_BOOST){p.current=config_audio_boost();p.reset=0;p.label=audio_boost_label_cb;p.preview=audio_boost_preview;p.commit=save_commit;}
 else if(r->id==APP_ICONS || r->id==APP_UI_FONT) {
  choice.font=r->id==APP_UI_FONT;
  snprintf(choice.saved,sizeof(choice.saved),"%s",choice.font?config_ui_font_id():config_icon_pack_id());
  p.count=choice_count(choice.font);p.current=choice_index(choice.font,choice.saved);p.reset=0;p.key=choice.font?"app.font":"app.icons";
  p.label=choice_label;p.desc_key=choice_key;p.preview=choice_preview;p.restore=choice_restore;p.commit=save_commit;p.ud=&choice;
 } else if(r->id==APP_SKIN) {p.current=g_cfg.hand_skin;p.label=skin_label;p.preview=skin_preview;p.commit=save_commit;}
 else if(r->id==APP_GLOVES) {p.current=g_cfg.hand_glove;p.label=glove_label;p.preview=glove_preview;p.commit=save_commit;}
 else if(r->id>=APP_HOTKEY && r->id<=APP_HOTKEY_LAST) {
  room=calloc(1,sizeof(*room));if(!room)return false;
  hotkey_pick *h=&room->hotkey;h->slot=r->id-APP_HOTKEY;
  p.count=h->count=hotkey_choices(h->combos);
  for(int i=0;i<h->count;i++)if(h->combos[i]==bb_settings_hotkey_get(h->slot))p.current=i;
  p.label=hotkey_label;p.commit=hotkey_commit;p.ud=h;
 } else if(r->id<APP_CUSTOMIZE) {
  room=calloc(1,sizeof(*room));if(!room)return r->choices!=NULL;
  system_pick *sys=&room->sys;
  if(!system_choices(s,r,sys)){free(room);return r->choices!=NULL;}
  if(sys->list.notice)p.title=sys->list.notice;
  p.options=sys->list.items;
  p.count=sys->count;p.current=sys->current;p.label=system_choice_label;p.commit=system_commit;p.ud=sys;
 } else return false;
 value_pick(s,&p);
 if(p.commit==system_commit)free(room->sys.list.items);
 free(room);
 return true;
}
/* The theme: the screens behind take the highlighted one at once; B keeps the old one. */
static __attribute__((noinline,section(".bb_menu.text.settings_appearance_finish")))
void appearance_finish(int original, bool accepted)
{
 if(bb_settings_turn()){
  if(!accepted)select_appearance(original,MENU_LOOK_RESUME);
  if(bb_settings_visible()){ui_page_navigate(PAGE_THEME_BACK);ui_swap_enter();}
 } else if(!accepted && g_cfg.theme!=original) {
  theme_show(original);
  if(theme_assets_sync_active)theme_assets_sync_active();
 }
}
static BB_MENU_CODE void appearance(settings_state *s)
{
 if(!bb_settings_visible())return;
 int original=g_cfg.theme,selected=original,settled=original,count=theme_count(),settle=0;
 flist_t list={0};
 bool accepted=false;
 if(theme_assets_load_preview && theme_pack_get)theme_assets_load_preview(theme_pack_get(selected));
 ui_page_navigate(PAGE_THEME_OPEN);ui_swap_enter();
 while(bb_settings_turn()) {
  if(dev_tick(false) || dev_ui_pending() || !bb_settings_visible())break;
  bool room=theme_is_room();
  input_poll();
  int previous=selected;
  u32 keys=input_keys_down();
#ifdef __3DS__
  static const ui_button_t bar[2]={{KEY_B,"Cancel",UI_ICON_BACK,false},{KEY_A,"Select",UI_ICON_CHECK,false}};
  int max_rows=theme_picker_has_preview()?R15_THEME_PICKER_MAX_ROWS:0;
  keys=r15_bar_card_touch_max(bar,2,false,count,&selected,max_rows,keys);
#endif
  u32 k=room?ui_card_input(&list,count,&selected,keys):ui_list_input_wrap(&list,count,&selected,keys,false);
  k=ui_swap_keys(k,UI_SWAP_MENU);
  if(k&KEY_B)break;
  bool confirm=(k&KEY_A)!=0;
  if(confirm || selected!=previous) {
   bool defer=!confirm && theme_get(selected)->look==BB_LOOK_ROOM && room_scene_file()!=NULL;
   settle=defer?20:0;
   if(select_appearance(selected,confirm?MENU_LOOK_SELECT:MENU_LOOK_PREVIEW)) {
    if(confirm) {
     config_user_changed("theme");config_save();accepted=true;
     break;
    }
    if(!defer)settled=selected;
   } else if(!confirm) {
    settle=0;
   }
   if(!bb_settings_turn())break;
   if(!confirm && theme_assets_load_preview && theme_pack_get)theme_assets_load_preview(theme_pack_get(selected));
  } else if(settle>0 && --settle==0) {
   if(select_appearance(selected,MENU_LOOK_RESUME))settled=selected;
   else {
    theme_show(settled);
    if(theme_assets_sync_active)theme_assets_sync_active();
   }
   if(!bb_settings_turn())break;
  }
  if(room!=theme_is_room())list=(flist_t){0};
  if(theme_is_room())ui_card_update(&list,selected,count);
  else flist_update(&list,selected,count,UI_LIST_ROWS);
  s->theme_picker=true;
  extern void settings_appearance_present(settings_state *,flist_t *,int,int);
  settings_appearance_present(s,&list,selected,original);
 }
 if(theme_assets_release_preview)theme_assets_release_preview();
 s->theme_picker=false;
 appearance_finish(original,accepted);
}
#ifndef __3DS__
static __attribute__((noinline,section(".bb_menu.text.settings_bar_actions")))
int settings_bar_actions(settings_state *s, ui_button_t *bar, int n, const bb_settings_row *focused)
{
 if(focused->read_only)return n;
 if(reset_scope(s))bar[n++]=(ui_button_t){KEY_Y,"Reset",UI_ICON_TRASH,false};
 if(focused->can_clear)bar[n++]=(ui_button_t){KEY_X,s->context.game?"Inherit":"Default",UI_ICON_RESET,false};
 bar[n++]=(ui_button_t){KEY_A,primary_label(focused),row_in_place(focused)?UI_ICON_CHANGE:UI_ICON_OPEN,false};   /* a choice that cycles in place or a page / picker that opens */
 return n;
}
static int settings_bar(settings_state *s,ui_button_t *bar)
{
 int n=0;bar[n++]=(ui_button_t){KEY_B,"Back",UI_ICON_BACK,false};
 if(!s->count){bar[n++]=(ui_button_t){KEY_A,"Open",UI_ICON_OPEN,false};return n;}
 const bb_settings_row *focused=&s->rows[level(s)->selected].row;
 if(ui_value_card_pages(focused->label,focused->value)>1)bar[n++]=(ui_button_t){KEY_SELECT,"Next",UI_ICON_RIGHT,false};
 return settings_bar_actions(s,bar,n,focused);
}
#endif
static void settings_value_input(settings_state *s,u32 keys)
{
 if(!(keys&KEY_SELECT) || !s->count)return;
 bb_settings_row *row=&s->rows[level(s)->selected].row;
 int pages=ui_value_card_pages(row->label,row->value);
 s->value_page=(s->value_page+1)%pages;
 if(pages>1)sfx_play(SFX_MOVE);
}
/* L / R: the first row of the previous / next section (L inside a section: its own first row first);
   false at either end (no wrap). */
static bool heading_jump(settings_state *s,int dir)
{
 int *sel=&level(s)->selected,i=*sel;
 if(dir<0)while(i>0 && s->rows[i-1].row.kind!=BB_ROW_HEADING)i--;   /* this section's first row */
 if(dir<0 && i!=*sel){*sel=i;return true;}
 for(i+=dir;i>=0 && i<s->count;i+=dir)if(s->rows[i].row.kind==BB_ROW_HEADING)break;
 if(i<0 || i>=s->count)return false;
 if(dir<0)while(i>0 && s->rows[i-1].row.kind!=BB_ROW_HEADING)i--;
 while(i<s->count && s->rows[i].row.kind==BB_ROW_HEADING)i++;
 if(i>=s->count || i==*sel)return false;
 *sel=i;return true;
}
static void draw_bottom(void *);static void draw_top(void *);
static __attribute__((noinline,section(".bb_menu.text.setup_open_system_settings")))
void open_system_settings(settings_state *s,const bb_system_t *system)
{
 if(!push(s,PAGE_SYSTEM,system))
  ui_confirm_action("Settings unavailable","This system's settings could not be opened safely.","A  Back",s->context.running);
}
#ifdef __3DS__
#include "box_choices.inc"
#endif
/* Returns true when the row's own value was changed in place (its sound is the value's, decided by the caller).
   press: A (a row of 4 or more choices opens its picker; left / right change it in place). */
__attribute__((optimize("Os"))) static BB_MENU_CODE bool activate(settings_state *s,bb_settings_row *r,int direction,bool press)
{
#ifdef __3DS__
 if(r->id==APP_BOX_ART){s->art->error=NULL;push(s,PAGE_BOX_ART,level(s)->system);return false;}
 if(r->id>=APP_FACE && r->id<APP_FACE+3){art_choose(s,r->id-APP_FACE);return false;}
#endif
 if(r->id>=APP_SYSTEM){open_system_settings(s,bb_systems[r->id-APP_SYSTEM]);return false;}
 if(press && row_picker(r) && open_picker(s,r))return false;   /* the picker has its own sound and the rows are read again */
 if(r->id>=APP_HOTKEY && r->id<=APP_HOTKEY_LAST){bb_settings_hotkey_cycle(r->id-APP_HOTKEY,direction);return true;}
 switch(r->id) {
 case APP_CUSTOMIZE:push(s,PAGE_CUSTOMIZE,NULL);break;
 case APP_SYSTEMS:push(s,PAGE_SYSTEMS,NULL);break;
 case APP_COLLECTION:push(s,PAGE_COLLECTION,NULL);break;
 case APP_ABOUT:push(s,PAGE_ABOUT,NULL);break;
 case APP_ADVANCED:push(s,PAGE_ADVANCED,NULL);break;
 case APP_HANDS:push(s,PAGE_HANDS,NULL);break;
 case APP_UPDATES:bb_update_settings();break;
 case APP_THEME:
  if(press){appearance(s);break;}
  if(!select_appearance((g_cfg.theme+theme_count()+direction)%theme_count(),MENU_LOOK_SELECT))return false;
  config_user_changed("theme");config_save();return true;
 case APP_SIDE:config_rail_side_set(!effective_rail_side());input_touch_reset();return true;
 case APP_RAIL_LABELS:config_rail_labels_set(!effective_rail_labels());return true;
 case APP_BTN_STYLE:config_button_style_set(cycle_pref(config_button_style(),direction,2));reload_theme_assets();return true;
 case APP_PAPER:config_paper_style_set(cycle_pref(config_paper_style(),direction,BB_THEME_PAPER_PREF_COUNT));reload_theme_assets();return true;
 case APP_ICONS:choice_step(false,direction);return true;
 case APP_UI_FONT:choice_step(true,direction);return true;
 case APP_AUTO_DIM:{
  const bb_system_t *sys=s->ops_system;
  if(sys && sys->dim_preference){
   int choice=sys->dim_preference(BB_DIM_READ);
   if(!sys->dim_preference((choice+3+direction)%3))sfx_play(SFX_ERROR);
   return true;
  }
  static const int8_t order[3]={-1,1,0};
  int cur=config_auto_dim(),idx=cur<0?0:cur?1:2;
  config_auto_dim_set(order[(idx+3+direction)%3]);
  return true;
 }
 case APP_AUDIO_BOOST:{int next=(config_audio_boost()+AUDIO_BOOST_COUNT+direction)%AUDIO_BOOST_COUNT;config_audio_boost_set(next);audio_boost_apply_ndsp(next);return true;}
 case APP_SKIN:g_cfg.hand_skin=(g_cfg.hand_skin+HAND_SKINS+direction)%HAND_SKINS;config_save();return true;
 case APP_GLOVES:g_cfg.hand_glove=(g_cfg.hand_glove+HAND_GLOVES+direction)%HAND_GLOVES;config_save();return true;
 case APP_FOLDER:folders_requested=true;break;
 case APP_IMPORT:breadbox_import_start(false);break;
 case APP_BACKGROUND_WORK:
  if(!s->context.game)bb_background_work_open(settings_backdrop,s);
  break;
 case APP_CREDITS:bb_credits_run();if(!aptMainLoop())return false;break;
 case APP_INSTALL:bb_install_help_run();if(!aptMainLoop())return false;break;
 case APP_WELCOME:if(bb_welcome_open && bb_welcome_open())folders_requested=true;break;
 case APP_DRAWINGS:doodle_clear_all_ask(s->context.running);break;
#if R15_SAVE_SLOTS
 case APP_SAVE_SLOTS:
  /* Use commits the game's Active slot, which the list shelf's next launch reads. */
  bb_save_slots_open(level(s)->system,s->context.path,s->context.key,s->context.title,0,false,s->top);
  break;
#endif
 case APP_FORWARDER:{
  const bb_system_t *sys=level(s)->system;
  bb_forwarder_ui_open(sys,s->context.path,s->context.key,s->context.title,settings_backdrop,s);
  break;}
#if BB_PROGRESS_PATHS
 case APP_EARLIER:{                                   /* put back: the game's settings are read again */
  const bb_system_t *sys=level(s)->system;
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
  ui_menu_read_frame(Q_EARLIER_TITLE,settings_backdrop,s);
#endif
  int put=sys->shell->earlier_saves(s->context.path);
  if(put==BBP_EARLIER_CANCELLED)break;
  if(put<0)ui_confirm_ok(Q_EARLIER_TITLE,bb_earlier_problem(put),false);
  if(put>0){system_open(s,NULL);s->recovery_only=!system_open(s,sys);build_rows(s);}
  break;}
#endif
 default:
  if(s->ops)s->ops->change(r->id,direction);
  else {const bb_system_t *sys=level(s)->system;if(sys && sys->setting_change)sys->setting_change(r->id,direction);}
  return true;
 }
 return false;
}
static __attribute__((noinline,section(".bb_menu.text.settings_clear_row"))) void clear_row(settings_state *s,bb_settings_row *row)
{
 if(row->id>=APP_HOTKEY && row->id<=APP_HOTKEY_LAST) {
  if(ui_confirm_destructive_action("Restore shared value?","Applies to all systems. Restore this value to its built-in default. Game exceptions and saved data are kept.","A  Restore",s->context.running) && bb_settings_visible()){bb_settings_hotkey_default(row->id-APP_HOTKEY);}
 } else if(row->id==APP_SIDE){config_rail_side_set(-1);input_touch_reset();sfx_play(SFX_VALUE);}
 else if(row->id==APP_RAIL_LABELS){config_rail_labels_set(-1);sfx_play(SFX_VALUE);}
 else if(row->id==APP_BTN_STYLE){config_button_style_set(-1);reload_theme_assets();sfx_play(SFX_VALUE);}
 else if(row->id==APP_PAPER){config_paper_style_set(-1);reload_theme_assets();sfx_play(SFX_VALUE);}
 else if(row->id==APP_ICONS){choice_set(false,0);sfx_play(SFX_VALUE);}
 else if(row->id==APP_UI_FONT){choice_set(true,0);sfx_play(SFX_VALUE);}
 else if(row->id==APP_AUTO_DIM){
  if(s->ops_system && s->ops_system->dim_preference){
   if(!s->ops_system->dim_preference(BB_DIM_CLEAR)){sfx_play(SFX_ERROR);return;}
  }else config_auto_dim_set(-1);
  sfx_play(SFX_VALUE);
 }
 else if(row->id==APP_AUDIO_BOOST){config_audio_boost_set(0);config_user_forget("audio_boost");audio_boost_apply_ndsp(0);sfx_play(SFX_VALUE);}
 else if(row->source==BB_SOURCE_ALL) {
  if(ui_confirm_destructive_action("Restore shared value?","Applies to all systems. Restore this value to its built-in default. Game exceptions and saved data are kept.","A  Restore",s->context.running) && s->ops && bb_settings_visible())s->ops->clear(row->id);
 } else if(s->ops){s->ops->clear(row->id);sfx_play(SFX_VALUE);}
 else {const bb_system_t *sys=level(s)->system;if(sys && sys->setting_clear){sys->setting_clear(row->id);sfx_play(SFX_VALUE);}}
}
static void settings_backdrop(void *ud){settings_state *s=ud;if(s->top)s->top(s->top_ud);else libui_draw_backdrop();}
bool bb_settings_child_tag_visible(void){return !active || !state_ptr || !state_ptr->from_game || state_ptr->context.running;}
static void scope_tag(void *ud);
bool bb_settings_child_top(void)
{
 if(!active || !state_ptr)return false;
 ui_destination_draw_top(state_ptr->scene?state_ptr->scene:&state_ptr->backdrop,scope_tag,state_ptr);return true;
}
/* One frame's keys on the current page, before the swap gate: list moves, heading skips and jumps, title taps. */
/* The page's name for its drawing (doodle.h); none in a game: the pause pages get no drawings. */
static BB_MENU_CODE const char *settings_doodle(const settings_state *s,char *out,size_t size)
{
 const settings_level *l=&s->levels[s->depth-1];
 if(s->context.running || s->theme_picker || s->scene_visibility<1)return NULL;   /* in a game; still arriving */
 return doodle_settings_name(out,size,s->from_game?(s->context.key?s->context.key:""):NULL,(int)l->page,l->system?l->system->id:NULL);
}
static __attribute__((noinline,section(".bb_menu.text.settings_doodle_keys")))
u32 settings_doodle_keys(settings_state *s,u32 keys)
{
 char page[DOODLE_KEY_MAX*2];
 return doodle_page_input(keys,settings_doodle(s,page,sizeof(page)),&(doodle_page_draw){draw_top,draw_bottom,NULL,s});
}
static BB_MENU_CODE u32 settings_keys(settings_state *s)
{
 u32 keys=input_keys_down();
 if(ui_page_entry_blocked(PAGE_SETTINGS_OPEN,false))return keys&KEY_B;
 settings_level *l=level(s);int before=l->selected;
#ifndef __3DS__
 ui_button_t bar[UI_BAR_MAX];int nbar=settings_bar(s,bar);
#endif
#ifdef __3DS__
 bool was_scope=s->scope_focus;
#endif
 if(keys || s->scope_focus){keys=scope_keys(s,keys,false);if(!keys)return 0;}
 keys=settings_doodle_keys(s,keys);
 if(!bb_settings_visible())return 0;
#ifdef __3DS__
 if(keys&KEY_TOUCH){
  touchPosition tp;hidTouchRead(&tp);
  const bb_settings_row *f=s->count>0?&s->rows[l->selected].row:NULL;
  const char *primary=was_scope?NULL:primary_label(f);
  int rhit=-1;
  u32 rk=r15_settings_touch_dispatch(primary,!was_scope && f && !f->read_only && f->can_clear,
                                     s->context.game?"Inherit":"Default",reset_scope(s),
                                     (float)tp.px,(float)tp.py,&rhit);
  if(rk)return (keys&~KEY_TOUCH)|rk;
  if(rhit>=0){
   int scroll=l->selected>=R15_SETTINGS_VISIBLE_ROWS?l->selected-R15_SETTINGS_VISIBLE_ROWS+1:0;
   int target=scroll+rhit;
   if(target>=0 && target<s->count && s->rows[target].row.kind!=BB_ROW_HEADING){
    if(!was_scope && target==l->selected)return (keys&~KEY_TOUCH)|KEY_A;
    l->selected=target;s->value_page=0;return ui_moved(keys&~KEY_TOUCH);
   }
  }
  return keys&~KEY_TOUCH;
 }
 const u32 pressed=keys;
#else
 const u32 pressed=ui_bar_input(bar,nbar,keys);
#endif
 u32 k=ui_card_input(&s->list,s->count,&l->selected,pressed);
 if(before!=l->selected && s->count && s->rows[l->selected].row.kind==BB_ROW_HEADING) {   /* headings are passed over */
  /* the pressed direction decides (the list wraps, so the new row may be above or below); a fresh press past the
     first or last row wraps to the other end, a held one stops there */
  const u32 up=KEY_UP|KEY_CPAD_UP,down=KEY_DOWN|KEY_CPAD_DOWN;
  const bool tapped=pressed&KEY_TOUCH;   /* a tap lands where it lands: its position decides */
  int dir=!tapped && (k&down)?1:!tapped && (k&up)?-1:l->selected<before?-1:1;
  int next=l->selected+dir;
  if(next<0 || next>=s->count)next=(!tapped && (pressed&(dir>0?down:up)))?(dir>0?0:s->count-1):before;
  l->selected=next;
 }
 if(l->selected<0 || l->selected>=s->count)l->selected=0;
 if(before==l->selected && (pressed&KEY_A) && !(k&KEY_A)) {   /* a move undone (a heading with nothing past it): */
  int same=before;k|=ui_card_input(&s->list,s->count,&same,KEY_A)&KEY_A;   /* A as the card takes it on the lit row */
 }
 if(before!=l->selected)s->value_page=0;
 if((k&(KEY_L|KEY_R)) && heading_jump(s,(k&KEY_L)?-1:1)){s->value_page=0;sfx_play(SFX_JUMP);k=ui_moved(k);}   /* a section jump with A: the move only */
 if((k&KEY_TOUCH) && ui_card_title_hit(&s->list))k|=KEY_B;   /* tapping the title goes back */
 return k;
}
/* The stack knows which child page changed. Theme and other nested
 * controllers route their own input and return. */
static BB_MENU_CODE void settings_turn(settings_page child, settings_page parent, bool back)
{
 static const page_route routes[PAGE_COUNT][2] BB_MENU_CONST = {
  [PAGE_CUSTOMIZE] = { PAGE_CUSTOMIZE_OPEN, PAGE_CUSTOMIZE_BACK },
  [PAGE_HANDS] = { PAGE_HANDS_OPEN, PAGE_HANDS_BACK },
  [PAGE_SYSTEMS] = { PAGE_SYSTEMS_OPEN, PAGE_SYSTEMS_BACK },
  [PAGE_SYSTEM] = { PAGE_SYSTEM_OPEN, PAGE_SYSTEM_BACK },
  [PAGE_ADVANCED] = { PAGE_SYSTEM_ADVANCED_OPEN, PAGE_SYSTEM_ADVANCED_BACK },
  [PAGE_COLLECTION] = { PAGE_SETTINGS_COLLECTION_OPEN, PAGE_SETTINGS_COLLECTION_BACK },
  [PAGE_BOX_ART] = { PAGE_THEME_OPEN, PAGE_THEME_BACK },
  [PAGE_ABOUT] = { PAGE_ABOUT_OPEN, PAGE_ABOUT_BACK },
 };
 if (child == PAGE_ADVANCED && parent == PAGE_TOP)
  ui_page_navigate(back ? PAGE_GLOBAL_ADVANCED_BACK : PAGE_GLOBAL_ADVANCED_OPEN);
 else
  ui_page_navigate(routes[child][back]);
}
static __attribute__((noinline,section(".bb_menu.text.settings_refresh_row"))) void refresh_row(settings_state *s,int id)
{
 bb_settings_row row;
 if(s->ops && s->ops->refresh_row && s->ops->refresh_row(id,&row))
  cache_row(s,level(s)->selected,row);
 else
  build_rows(s);
}
/* What the gated keys do on the current page. False: Settings closes. */
static __attribute__((noinline,noclone,optimize("Os"),section(".bb_menu.text.settings_act"))) bool settings_act(settings_state *s,u32 k,const ui_destination *scene,bool *resume)
{
 if(!bb_settings_visible())return false;
 settings_level *l=level(s);bb_settings_row *row=s->count?&s->rows[l->selected].row:NULL;
 if(scene && scene->settled && !scene->settled(scene->userdata) && !ui_page_turns()){if(!(k&KEY_B))sfx_cancel();k&=KEY_B;}   /* still arriving: only B acts */
 settings_value_input(s,k);
 if(k&KEY_B){
  settings_page child=l->page;
#ifdef __3DS__
  if(child==PAGE_BOX_ART && s->art)s->art->target.show(-1,NULL,false);
#endif
  if(!pop(s))return false;
  settings_turn(child,level(s)->page,true);ui_swap_enter();return true;
 }
 if(!row)return true;
 if(row->read_only && (k&(KEY_A|KEY_LEFT|KEY_RIGHT|KEY_X|KEY_Y))){sfx_play(SFX_ERROR);return true;}
 if((k&KEY_Y) && reset_scope(s)){
  reset(s);
  if(!bb_settings_visible())return false;
  build_rows(s);
 } else if((k&KEY_X) && row->can_clear){
  int id=row->id;
  clear_row(s,row);
  if(!bb_settings_visible())return false;
  refresh_row(s,id);
 }
 else if((k&(KEY_A|KEY_LEFT|KEY_RIGHT)) && row->kind!=BB_ROW_HEADING && (row->kind==BB_ROW_VALUE || (k&KEY_A))) {
  char was[64];snprintf(was,sizeof(was),"%s",row->value?row->value:"");
  int depth=s->depth,id=row->id;s->value_page=0;
  bool in_place=activate(s,row,k&KEY_LEFT?-1:1,(k&KEY_A)!=0);
  if(!bb_settings_turn())return false;
  if(s->depth!=depth){settings_turn(level(s)->page,l->page,false);ui_swap_enter();return true;}   /* a page opened: its rows are built */
  refresh_row(s,in_place?id:-1);
  if(in_place) {   /* one sound for the change; a value that did not move (a fixed or unavailable row) is silent */
   const char *now=s->rows[level(s)->selected].row.value;
   if(!now || !strcmp(now,was))sfx_cancel();
   else sfx_play(!strcmp(was,"On") || !strcmp(was,"Off") ? SFX_TOGGLE : SFX_VALUE);
  }
 } else if(k&KEY_A)sfx_cancel();   /* a heading: nothing to open */
 if(s->ops && s->ops->resume_requested && s->ops->resume_requested()){*resume=s->context.running;return false;}
 return !folders_requested;
}
static __attribute__((noinline,section(".bb_menu.text.settings_poll"))) void settings_poll(settings_state *s)
{
 if(!s->ops || !s->ops->poll || !s->ops->poll())return;
 s->reserve_stale=true;
 refresh_row(s,-1);
}
BB_MENU_CONST static const char pace_name[]="settings";
BB_MENU_CONST static const char pace_enter[]="settings enter";
BB_MENU_CONST static const char pace_exit[]="settings exit";
__attribute__((optimize("Os"))) static bool run_model(const bb_system_t *system,const bb_settings_context *context,void (*top)(void *),void *ud,const ui_destination *scene)
{
 // A nested run would overwrite the state referenced by the installed backdrop.
 if(active || !bb_settings_turn())return false;
 u64 entered=svcGetSystemTick();
 settings_state *s=calloc(1,sizeof(*s));
 if(s)s->rows=calloc(SETTINGS_ROWS,sizeof(*s->rows));
 bb_text_open();   /* the description texts, until Settings closes (a missing file leaves the rows without) */
 if(!s || !s->rows){if(bb_settings_visible())ui_confirm_action("Settings unavailable","There is not enough free memory to open Settings.","A  Back",context->running);bb_text_close();free(s);return false;}
 state_ptr=s;
 s->from_game=context->game;s->context=*context;s->scene_visibility=scene?0:1;s->top=top;s->top_ud=ud;s->scene=scene;
 ui_clean_title(context->title?context->title:"",s->title,sizeof(s->title));
 s->backdrop=(ui_destination){.userdata=s,.draw_top=settings_backdrop};
 active=true;debug_capture=false;
 ui_page_navigate(PAGE_SETTINGS_OPEN);ui_swap_enter();
 /* From the room, the shelf or the empty page (not a pause: its caller armed the turn) the sheet turns in. Its card is there from the
  * first frame: the entrance fade it replaces would show an empty page under the curl. */
 if(!context->running && ui_page_turns())s->scene_time=UI_MOTION_CAMERA_S;
 if(!scene && ui_page_turn_busy())s->scene_time=UI_MOTION_UI_S;   /* opened by a page turn: the card is already there */
 const ui_destination *old_scene=ui_dialog_scene_set(scene?scene:&s->backdrop);
 if(scene && scene->enter)scene->enter(scene->userdata);
 u64 tick=svcGetSystemTick();
 /* A game's own Settings open on its system page; app Settings on the top list (or down to a given system). */
 bool opened=bb_settings_visible() && (context->game?push(s,PAGE_SYSTEM,system):push(s,PAGE_TOP,NULL) && (!system || (push(s,PAGE_SYSTEMS,NULL) && push(s,PAGE_SYSTEM,system))));
 if(!opened){
  if(bb_settings_visible())ui_confirm_action("Settings unavailable","This game's settings could not be opened safely. Return to your collection and try again.","A  Back",context->running);
  system_open(s,NULL);ui_dialog_scene_set(old_scene);bb_text_close();free(s->rows);s->rows=NULL;state_ptr=NULL;free(s);active=false;return false;
 }
#ifdef __3DS__
 if(context->game && !context->running && ud && top && !scene){
  s->art=calloc(1,sizeof(*s->art));
  if(s->art){
   s->art->target=*(const box_target *)ud;
   if(!box_work(s->art,settings_backdrop,s,box_read_choices)){free(s->art);s->art=NULL;}
   else {level(s)->selected=0;build_rows(s);}
  }
 }
#endif
 bool resume=false, back=false;
 while(bb_settings_turn()) {
  if(dev_tick(context->running)||dev_ui_pending()||!bb_settings_visible())break;
  u64 now=svcGetSystemTick();float dt=(now-tick)/(float)SYSCLOCK_ARM11;tick=now;if(dt>.05f)dt=.05f;
  if(scene && scene->tick)scene->tick(scene->userdata,dt);
  if(!bb_settings_visible())break;
  s->scene_time+=dt;s->page_time+=dt;
  /* the card arrives once, with Settings (in the room: as the camera settles); pages change without a fade */
  s->scene_visibility=ui_motion_ease((scene?s->scene_time-(UI_MOTION_CAMERA_S-UI_MOTION_UI_S):s->scene_time)/UI_MOTION_UI_S);
  ui_pause_motion(s->scene_visibility);
  settings_poll(s);
  input_poll();
  u32 k=ui_swap_keys(settings_keys(s),UI_SWAP_MENU);
  if(!settings_act(s,k,scene,&resume)){back=(k&KEY_B)!=0;break;}
  if(!bb_settings_visible())break;
  settings_level *l=level(s);
  ui_card_update(&s->list,l->selected,s->count);
  if(l->selected>0 && s->rows[l->selected-1].row.kind==BB_ROW_HEADING && s->list.scroll_target>l->selected-1)
   s->list.scroll_target=l->selected-1;   /* a section's first row keeps its heading in view */
  if(context->running)ui_pause_frame();else music_update();
  if(!bb_settings_turn())break;
  ui_begin();room_pace_frame(pace_name);ui_page_present(false,draw_top,draw_bottom,s);
  if(entered){room_pace_span(pace_enter,entered);entered=0;}
  if(sw_framelog && s->count>0) {   /* dev: what this presented frame showed */
   const bb_settings_row *f=&s->rows[l->selected].row;
   extern u32 ui_mark_ticks;   /* the highlighter's CPU time this frame (ui_mark.c) */
   log_printf("frame: settings t=%ums page=%d sel=%d hl=%.3f lift=%.3f vis=%.3f rows=%d mark=%uus value=%s\n",(unsigned)(svcGetSystemTick()/(SYSCLOCK_ARM11/1000)),l->page,l->selected,s->list.hl,
    l->selected<FLIST_MAX?s->list.lift[l->selected]:0.0f,s->scene_visibility,s->count,(unsigned)(ui_mark_ticks/(SYSCLOCK_ARM11/1000000)),f->value?f->value:"");
  }
 }
 if(scene && scene->leave && !folders_requested && bb_settings_turn()) {
  if (back && ui_page_turns()) sfx_cancel();   /* the returning page takes the Back sound */
  scene->leave(scene->userdata);float leaving=0,start_visibility=s->scene_visibility;tick=svcGetSystemTick();
  while(bb_settings_turn() && leaving<UI_MOTION_CAMERA_S && (!scene->settled || !scene->settled(scene->userdata))) {
   u64 now=svcGetSystemTick();float dt=(now-tick)/(float)SYSCLOCK_ARM11;tick=now;if(dt>.05f)dt=.05f;leaving+=dt;
   if(scene->tick)scene->tick(scene->userdata,dt);
   if(!bb_settings_visible())break;
   s->scene_visibility=ui_page_turns()?start_visibility:start_visibility*(1-ui_motion_ease(leaving/UI_MOTION_UI_S));ui_pause_motion(s->scene_visibility);   /* the sheet stays whole while the camera glides: it turns away after */
   music_update();ui_begin();ui_page_present(false,draw_top,draw_bottom,s);
  }
 }
 u64 left=svcGetSystemTick();ui_pause_motion(1);ui_dialog_scene_set(old_scene);
 if(s->from_game && !s->context.game)scope_bind(s,false);
 system_open(s,NULL);
 doodle_release();   /* the page closes: its drawing's memory goes with it */
 if(back && bb_settings_turn())ui_page_navigate(PAGE_SETTINGS_BACK);
#ifdef __3DS__
 free(s->art);
#endif
 active=false;hands_preview=false;debug_capture=false;bb_text_close();free(s->rows);s->rows=NULL;state_ptr=NULL;free(s);if(aptMainLoop())config_save();
 room_pace_span(pace_exit,left);return resume;
}
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
/* Open Settings (any page, nested or not) hold Setup's move: a game's settings bind to its loose or its folder files
 * for the whole visit, and their writes land before the move goes on (bb_menu_saves_wait) */
void bb_menu_saves_hold(bool on) __attribute__((weak));   /* bb_setup.c; host suites without it: no hold */
#define SETTINGS_HOLD(on) do { if (bb_menu_saves_hold) bb_menu_saves_hold(on); } while (0)
#else
#define SETTINGS_HOLD(on) ((void)0)
#endif
void bb_settings_run(const bb_system_t *system,const bb_settings_context *context,void (*top)(void *),void *ud)
{SETTINGS_HOLD(true);run_model(system,context,top,ud,NULL);SETTINGS_HOLD(false);}
BB_MENU_CODE void bb_settings_room_run(const ui_destination *scene, void (*look_changed)(void))
{
 if(active)return;
 room_look_changed=look_changed;
 bb_settings_context c={0};
 SETTINGS_HOLD(true);
 run_model(NULL,&c,NULL,NULL,scene);
 SETTINGS_HOLD(false);
 room_look_changed=NULL;
}
void bb_settings_game(const bb_system_t *sys,const char *path,const char *key,const char *title,void (*top)(void *),void *ud)
{
 bb_settings_context c={.path=path,.key=key,.title=title,.game=true};
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 ui_menu_read_frame("Options",top,ud);
#endif
 bb_settings_run(sys,&c,top,ud);
}
bool settings_ui_run(bool game,void (*top)(void *))
{bb_settings_context c={.game=game,.running=game,.title=game?bb_session_title():NULL};return run_model(game?bb_session_system():NULL,&c,top,NULL,NULL);}
bool settings_ui_take_folders(void){bool r=folders_requested;folders_requested=false;return r;}
bool settings_ui_hands_row(void){return hands_preview && room_show_hands;}
bool settings_ui_active(void){return active;}
bool settings_ui_debug_capture(void){return active && debug_capture;}
static __attribute__((noinline,section(".bb_menu.text.settings_debug_capture")))
bool set_debug_capture(const char *key)
{
 if(!active || !state_ptr || (strcmp(key,"debug-on") && strcmp(key,"debug-off")) || !bb_settings_visible())return false;
 debug_capture=!strcmp(key,"debug-on");
 build_rows(state_ptr);
 return true;
}
bool settings_ui_debug_key(const char *key)
{
 return set_debug_capture(key);
}
static __attribute__((noinline,section(".bb_menu.text.settings_session_cheats")))
bool settings_session_cheats(void)
{
 const bb_system_t *s=bb_session_system();
 return s ? bb_cheats_ui(s->cheats,true) : false;
}
#ifndef BB_HOME_IMAGE_BUILD
bool settings_ui_cheats(void)
{
 return bb_settings_visible() && settings_session_cheats();
}
#endif
#include "components/settings_ui.inc"
