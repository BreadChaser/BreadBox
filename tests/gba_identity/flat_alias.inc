/* Two shelf entries, one cartridge. The first path has already imported its
 * 0.9.x progress. The other has never been played, or just published its
 * released path record before a failed launch. No real cartridge data. */
#define VIDEO_ROOT "sdmc:/roms/Game_Boy_Advance_Video_-_Pokemon_-_Volume_1.gba"
#define VIDEO_SET "sdmc:/roms/(2001) Nintendo Game Boy Advance - V1.3"
#define VIDEO_DIR VIDEO_SET "/Games/GBA Video"
#define VIDEO_NAME "Game Boy Advance Video - Pokemon - Volume 1 (USA)"
#define VIDEO_COPY VIDEO_DIR "/" VIDEO_NAME ".gba"

static void alias_launch(const char *path,const char *expected,const gba_cart_id *cart)
{
 char key[GBA_ID_LEN],folder[512],record[512],source[512];
 gba_cart_id saved;
 gba_saveid_route_scope(folder,sizeof folder);
 bool opened=gba_saveid_open(path,key);
 gba_rom_owner_path(path,record);
 assert(gba_saveid_read_rom_owner(record,source,&saved));
 assert(!strcmp(path,source) && !memcmp(cart->digest,saved.digest,sizeof saved.digest));
 if(!opened)fprintf(stderr,"flat launch refused after publishing %s\n",record);
 assert(opened && !strcmp(key,expected) && !folder[0] && !gba_saveid_progress_folder(key));
 assert(gba_saveid_session_owner(key) && !memcmp(gba_saveid_session_owner(key),cart->digest,sizeof cart->digest));
 gba_saveid_close();
 gba_saveid_route_scope(NULL,0);
 bbp_session_end();
}

static int flat_alias_fixture(bool retry)
{
 extern bool bbp_host_launch_moves;
 bbp_host_launch_moves=false;
 assert(!mkdir("sdmc:/roms",0700) && !mkdir(VIDEO_SET,0700) && !mkdir(VIDEO_SET "/Games",0700) && !mkdir(VIDEO_DIR,0700));
 set_code("MPAE",42);
 write_file(VIDEO_ROOT,rom,sizeof rom);
 write_file(VIDEO_COPY,rom,sizeof rom);
 gba_cart_id cart;
 assert(gba_cart_identify(VIDEO_ROOT,&cart) && cart.size==33554432);
 char key[GBA_ID_LEN],file[512],copy[512],active[512],state[512];
 gba_legacy_names names;
 assert(gba_legacy_find_names(VIDEO_ROOT,&cart,names));
 const char *sample=names[GBA_LEGACY_SAMPLE],*full=names[GBA_LEGACY_FULL];
 const char *stems[]={names[GBA_LEGACY_NAME],VIDEO_NAME};
 const char *ids[]={sample,full};
 static unsigned char old[131072],current[131072],point[557116],tagged[557116];
 memset(current,71,sizeof current);
 memset(point,92,sizeof point);
 bb_state_header h={.version=1,.bytes=557084-sizeof h,.content_bytes=cart.size};
 memcpy(h.magic,"BBGBAST1",sizeof h.magic);
 h.identity=crc32(0,cart.header,sizeof cart.header);
 h.crc=crc32(0,point+sizeof h,h.bytes);
 memcpy(point,&h,sizeof h);
 memcpy(tagged,point,557084);
 h.version=2;
 memcpy(tagged,&h,sizeof h);
 memcpy(tagged+557084,cart.digest,sizeof cart.digest);
 for(unsigned i=0;i<2;i++) {
  char claim[64];
  int n=snprintf(claim,sizeof claim,"%s\n",ids[i]);
  snprintf(file,sizeof file,SAVES "/%s.id",stems[i]);write_file(file,claim,n);
  snprintf(file,sizeof file,SAVES "/%s.id.bad",stems[i]);write_file(file,claim,n-1);
  snprintf(file,sizeof file,SAVES "/%s.sav",ids[i]);write_file(file,old,sizeof old);
  snprintf(file,sizeof file,STATES "/%s.state10",ids[i]);write_file(file,point,557084);
  snprintf(file,sizeof file,STATES "/%s.state10.bak",ids[i]);write_file(file,point,557084);
 }
 snprintf(file,sizeof file,STATES "/%s.state10.thm",sample);write_file(file,old,76824);
 snprintf(file,sizeof file,STATES "/%s.state10.time",sample);write_file(file,old,8);
 snprintf(file,sizeof file,STATES "/%s.state10.time.bak",sample);write_file(file,old,8);
 snprintf(file,sizeof file,APP_SD_ROOT "/config/%s.ini",sample);write_file(file,old,40);
 /* Build genuine claims, owner and import receipts using the released route. */
 assert(gba_saveid_open(VIDEO_ROOT,key));
 gba_saveid_close();
 snprintf(active,sizeof active,SAVES "/%s.sav",key);
 assert(safe_verify(active,old,sizeof old));
 write_file(active,current,sizeof current);
 snprintf(state,sizeof state,STATES "/%s.state10",key);
 assert(safe_verify(state,tagged,sizeof tagged));
 snprintf(file,sizeof file,SAVES "/%s.imported",key);
 struct stat st;
 assert(!stat(file,&st) && st.st_size==3872);
 write_file(SAVES "/" VIDEO_NAME ".sav",old,sizeof old);
 write_file(STATES "/" VIDEO_NAME ".state10",point,557084);
 write_file(STATES "/" VIDEO_NAME ".state10.bak",point,557084);
 gba_rom_owner_path(VIDEO_COPY,copy);
 assert(!strcmp(copy,SAVES "/ab4fda5223663b77.rom-owner") && access(copy,F_OK));
 if(retry) {
  char again[GBA_ID_LEN];
  assert(gba_saveid_open(VIDEO_COPY,again) && !strcmp(key,again));
  gba_saveid_close();
 }
 bbm_cards cards={.ask=answer_path};
 bbm_set_cards(&cards);   /* enable the launch's memo of the missing record */
 for(unsigned i=0;i<3;i++) {
  alias_launch(i==1?VIDEO_ROOT:VIDEO_COPY,key,&cart);
  assert(safe_verify(active,current,sizeof current) && safe_verify(state,tagged,sizeof tagged));
  for(unsigned j=0;j<2;j++) {
   snprintf(file,sizeof file,SAVES "/%s.sav",ids[j]);assert(safe_verify(file,old,sizeof old));
   snprintf(file,sizeof file,STATES "/%s.state10",ids[j]);assert(safe_verify(file,point,557084));
  }
  assert(safe_verify(SAVES "/" VIDEO_NAME ".sav",old,sizeof old));
  assert(safe_verify(STATES "/" VIDEO_NAME ".state10",point,557084));
  assert(gba_legacy_foreign_proof(VIDEO_COPY,&cart,key)==BBP_LEGACY_PRESENT);
 }
 bbm_set_cards(NULL);
 assert(!choices_seen && !path_asked && !play_without_calls);
 puts(retry?"PASS flat alias after interrupted launch":"PASS first flat alias launch");
 return 0;
}
