static BB_MENU_CODE bool scope_choose(settings_state *s,bool system)
{
 if(!scope_bind(s,system))return false;
 s->value_page=0;
 s->reserve_stale=true;
 level(s)->selected=0;
 s->list=(flist_t){0};
 build_rows(s);
 return true;
}
static BB_MENU_CODE u32 scope_keys(settings_state *s,u32 keys,bool diagram)
{
 if(!scope_available(s))return keys;
#ifdef __3DS__
 if(keys&KEY_TOUCH){
  touchPosition tp;hidTouchRead(&tp);
  int side=r15_scope_tabs(NULL,NULL,false,false,tp.px,tp.py);
  if(side>=0){
   s->scope_focus=true;
   sfx_play(scope_choose(s,side!=0)?SFX_VALUE:SFX_ERROR);
   return 0;
  }
  s->scope_focus=false;
 }
#endif
 if(s->scope_focus){
  if(keys&(KEY_LEFT|KEY_RIGHT|KEY_CPAD_LEFT|KEY_CPAD_RIGHT)){
   sfx_play(scope_choose(s,(keys&(KEY_RIGHT|KEY_CPAD_RIGHT))!=0)?SFX_VALUE:SFX_ERROR);
   return 0;
  }
  if(keys&(KEY_DOWN|KEY_CPAD_DOWN|KEY_B|KEY_L|KEY_R)){
   s->scope_focus=false;
   if(keys&(KEY_DOWN|KEY_CPAD_DOWN)){sfx_play(SFX_MOVE);return 0;}
  }
  return keys&(KEY_B|KEY_L|KEY_R|KEY_Y);
 }
 if(keys&(KEY_UP|KEY_CPAD_UP)){
  int i=level(s)->selected;
  while(i>0 && s->rows[i-1].row.kind==BB_ROW_HEADING)i--;
  if(diagram || !i){s->scope_focus=true;sfx_play(SFX_MOVE);return 0;}
 }
 return keys;
}
#ifdef __3DS__
bool bb_scope_diagram_active(void){return scope_available(state_ptr);}
bool bb_scope_draw(void)
{
 settings_state *s=state_ptr;
 if(!scope_available(s))return false;
 const bb_system_t *sys=s->ops_system;
 r15_scope_tabs(sys->name,sys->short_name,!s->context.game,s->scope_focus,-1,-1);
 return true;
}
u32 bb_scope_diagram_keys(u32 keys,bool top)
{
 if(!top && !state_ptr->scope_focus && (keys&(KEY_UP|KEY_CPAD_UP)))return keys;
 return scope_keys(state_ptr,keys,true);
}
#endif
