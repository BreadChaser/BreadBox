/* The old PS1-only strip is gone. Only the shared Load tag opens Backups. */
static void strip_tap_ps1(void)
{
	char prefix[4200];
	int s; states_pick_t pick = { .page = STATES_PAGE_SLOTS };
	snprintf(prefix, sizeof(prefix), "%s/stripA", dir);
	seed("stripA", 2, 0xe2, 0xe2e2, 1000); seed("stripA", 3, 0xe3, 0xe3e3, 1100);
	io_reset();
	assert(run_board(false, prefix, &s, 2, "..Tc....b", &pick) == -1);   /* B leaves from the page the tap reached: no slot was loaded */
 for(unsigned f=0;f<frame_count && f<FRAMES;f++)assert(seen[f].page==STATES_PAGE_SLOTS);
 ui_button_t rail[PC_BAR_MAX];
 for(int used=0;used<=1;used++)for(int slot=0;slot<=1;slot++){
  assert(pc_bar_build(rail,false,false,used,slot,true)==4);
  assert(rail[1].key==KEY_X && rail[2].key==KEY_A && rail[3].key==KEY_R);
  assert(rail[1].on==(used && slot?0:R15_BAR_DISABLED));
  assert(rail[2].on==(used?0:R15_BAR_DISABLED));
 }
 int before=sheet_visits;
 sheet_missing=true;
 assert(run_board(false,prefix,&s,2,"..RRb",&pick)==-1 && sheet_visits==before);
 for(int i=0;i<slot_view.nbar;i++)assert(slot_view.bar[i].key!=KEY_R);
 sheet_missing=false;
 assert(run_board(false,prefix,&s,2,"..Rb",&pick)==-1 && sheet_visits==before+1);
 assert(run_board(true,prefix,&s,2,"..Rb",&pick)==-1 && sheet_visits==before+1);
	io_reset();
	assert(run_board(true, prefix, &s, 2, "..Tc....b", &pick) == -1);
	for (unsigned f = 0; f < frame_count && f < FRAMES; f++) assert(seen[f].page == STATES_PAGE_SLOTS);

 char path[4400];
 slot_path(path,sizeof path,prefix,STATE_AUTO,false);
 write_sealed_ps1_state(path,0x62,2000,88);
 bb_save_continue_held=false;
 assert(run_board(false,prefix,&s,2,"....................Tcx.a.b",&pick)==STATES_PAGE_RING);
 assert(pick.page==STATES_PAGE_RING && !strcmp(pick.entry.path,path) && s==2);
 pick=(states_pick_t){0};
 assert(run_board(true,prefix,&s,2,"........Tc...b",&pick)==-1);
 assert(!slot_view.has_continue);

 /* Force picture publication into a later second than serialization. */
 slot_path(path,sizeof path,prefix,1,false);
 write_sealed_ps1_state(path,0x11,3000,89);
 static u16 pixels[TW*TH];pixels[0]=0x2727;
 assert(state_thumb_save_at(prefix,1,pixels,3001));
 hist_entry_t old;
 assert(states_backup_slot(path,"stripA",&old)==1 && old.thumb);
 write_sealed_ps1_state(path,0x12,4000,90);
 pixels[0]=0x3131;assert(state_thumb_save_at(prefix,1,pixels,4001));
 sheet_pixel=0;
 assert(run_board(false,prefix,&s,1,"R...b",&pick)==-1);
 assert(sheet_pixel==0x2727);
}
