/* Reuse the Auto-saves card for both Continue prompts. This entry has
 * no access to postcard operations or to other pages. */
BB_MENU_CODE int bb_older_pick(const hist_entry_t *points,int count,hist_preview picture)
{
 if(count<1 || count>2*HIST_RING)return -1;
 browser_t *b=calloc(1,sizeof *b);
 if(!b)return -1;
 b->page=STATES_PAGE_RING;b->older=true;b->ring_n=count;
 b->points=points;slot_t *preview=&b->slot[PC_CONTINUE];
 int shown=-1;u16 *px=malloc(TW*TH*2);
 state_list.init=false;
 int result=-1;
 while(aptMainLoop()){
  if(dev_tick(true))break;
  input_poll();
  ui_button_t bar[STATES_BAR_MAX];int n=states_bar(b,bar);
  u32 k=states_bar_touch(bar,n,true,false,count,&b->ring_sel,input_keys_down());
  k=STATES_PAPER?ui_card_input_ends(&state_list,count,&b->ring_sel,k):
    ui_list_input(&state_list,count,&b->ring_sel,k,false);
  k=ui_swap_keys(k,KEY_A);
  if(k&KEY_B)break;
  if(k&KEY_A){result=b->ring_sel;break;}
  if(STATES_PAPER)ui_card_update(&state_list,b->ring_sel,count);
  else flist_update(&state_list,b->ring_sel,count,UI_LIST_ROWS);
  if(shown!=b->ring_sel){
   if(preview->tex_ok)C3D_TexDelete(&preview->tex);
   shown=b->ring_sel;preview->saved=points[shown].when;
   preview->tex_ok=px && picture(points+shown,px) && make_tex(&preview->tex,px);
  }
  ui_pause_frame();ui_begin();ui_page_present(true,draw_top,draw_bottom,b);
 }
 if(preview->tex_ok)C3D_TexDelete(&preview->tex);
 free(px);free(b);return result;
}

static BB_MENU_CODE bool ps1_older_probe(hist_entry_t *e,bool previous,bool verify)
{
 safe_format_t fmt=postcard_format();
 FILE *f=fopen(e->path,"rb");
 if(!f)return false;
 struct stat st;state_trailer_t t;
 bool ok=!fstat(fileno(f),&st) && ps1_state_read_sealed(f,st.st_size,&fmt,verify,&t);
 if(fclose(f) || !ok)return false;
 if(previous){
  e->kind=t.reason==STATE_WHY_TIMER?HIST_TIMER:HIST_EXIT;
  e->when=t.saved;
 }
 return true;
}

static BB_MENU_CODE int ps1_pick_older(const hist_entry_t *points,int count,hist_preview unused)
{
 (void)unused;
 bb_loading_pause(true);
 int answer=bb_older_pick(points,count,ps1_history_picture);
 bb_loading_pause(false);
 return answer;
}

static BB_MENU_CODE int ps1_older(const char *prefix,states_pick_t *pick)
{
 char path[PATH_LEN];hist_entry_t one;
 slot_path(path,sizeof path,prefix,STATE_AUTO,false);
 const char *group=ps1_progress_ring_group(prefix);
 if(!history_choose(group,path,".sta",ps1_older_probe,pick?ps1_pick_older:NULL,&one))return pick?-1:0;
 if(!pick)return 1;
 pick->entry=one;older_pending=true;return STATES_PAGE_RING;
}
