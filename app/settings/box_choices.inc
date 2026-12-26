/* The ordinary Settings page and value picker own input, animation and rows.
 * The caller keeps the shelf mapped until all reads have finished. */
static const char *art_title(void){return "Box art";}
static void art_rows(settings_state *s)
{
 box_choices *c=s->art;
 if(!c)return;
 static const char *const names[]={"Front","Spine","Back"};
 for(int i=0;i<3;i++)
  append(s,(bb_settings_row){.id=APP_FACE+i,.kind=BB_ROW_ACTION,.label=names[i],
   .value=art_name(c,i,c->faces[i].current),.no_description=true});
 if(c->error)heading(s,c->error);
}
static void art_accept(int i,void *arg){(void)arg;state_ptr->art_choice=i;}
#if BB_PROGRESS_PATHS
static const char *browse_label(int i,void *arg)
{
 const bb_slot_pick_item *items=arg;
 return items[i].label;
}
static int browse_choose(const char *title,const char *eyebrow,const char *empty,const bb_slot_pick_item *items,int count,int initial)
{
 (void)eyebrow;(void)initial;
 settings_state *s=state_ptr;
 bb_slot_pick_item nothing={.label=empty};
 bool empty_folder=count==0;
 if(empty_folder){items=&nothing;count=1;}
 value_picker p={.title=title,.count=count,.current=PICKER_NONE,.reset=PICKER_NONE,
  .label=browse_label,.commit=art_accept,.ud=(void *)items};
 s->art_choice=-1;
 value_pick(s,&p);
 return empty_folder?-1:s->art_choice;
}
#endif
static void art_pick_face(settings_state *s,int face)
{
 box_choices *c=s->art;
 c->error=NULL;c->face=face;c->index=-1;
 c->target.show(face,NULL,false);
 value_picker p={.title=art_title(),.count=art_total(c),.current=c->faces[face].current,
  .reset=PICKER_NONE,.label=art_label,.commit=art_accept,.ud=c};
 s->art_choice=-1;
 value_pick(s,&p);
 if(s->art_task.fn){
  if(s->art_choice!=c->index)__atomic_store_n(&c->stop,1,__ATOMIC_RELEASE);
  if(!box_wait(c,settings_backdrop,s,&s->art_task))s->art_choice=-1;
  if(c->stop)c->index=-1;
  c->stop=0;s->art_task.fn=NULL;
 }
 free(c->packed);c->packed=NULL;
 c->target.show(face,NULL,false);
 int index=s->art_choice;
 if(index<0 || !bb_settings_visible())return;
 bool ready=index==c->index && c->ok;
 art_path(c,index);
 if(index==p.count-1){
#if BB_PROGRESS_PATHS
  bb_slot_picker browser={.choose=browse_choose,.alert=ui_confirm_ok};
  if(!bb_picture_browse(&browser,c->selected))return;
  ready=false;
#else
  return;
#endif
 }
 if(index && !ready){
  bool ok=box_work(c,settings_backdrop,s,box_read_preview);
  free(c->packed);c->packed=NULL;
  if(!ok){
   if(c->stop){c->stop=0;return;}
   c->error=bb_text("box.bad");
   return;
  }
 }
 while(!covers_library_try_begin()){
  if(!bb_settings_turn())return;
  ui_menu_read_frame(art_title(),settings_backdrop,s);
 }
 bool saved=box_work(c,settings_backdrop,s,box_store_choice);
 covers_library_end();
 if(!saved){
  c->error=bb_text("box.save");
  return;
 }
 c->target.refresh();
 box_work(c,settings_backdrop,s,box_read_choices);
}
static void art_choose(settings_state *s,int face)
{
 art_pick_face(s,face);
 free(s->art->download);
 s->art->download=NULL;
}
