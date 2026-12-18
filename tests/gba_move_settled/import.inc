/* Save Slots -> Import save on the verified replacement. Exercise the same visit and overlay
 * as the game card. The SD browser may not enter BreadBox's own saves to select the donor. */
#include "save_slots_overlay.h"
#include <errno.h>
#define DROP_IN BBP_SAVE_IMPORT_DIR "/B.sav"
static unsigned import_step, refused;
static char *last_folder;
static unsigned char payload[sizeof ram];

static int choose_import(const char *title, const char *msg, const char *const *rows, int n, int lit)
{
	assert(title && msg && n && lit>=0 && lit<n);
	if (!strncmp(title,"SD card",7)) {
		assert(import_step==1);
		for (int i=0;i<n;i++) {
			assert(!strstr(rows[i],"Aster") && !strstr(rows[i],"Game Boy"));
			const char *leaf=strchr(rows[i],' ');
			if (!refused && rows[i][0]=='#' && leaf && !strcasecmp(leaf+1,"Saves/")) return i;
		}
		if (!refused) {
			assert(!strcmp(rows[n-1],"Next page"));
			return n-1;
		}
		return -1;
	}
	switch (import_step++) {
	case 0:
		assert(n==2 && !strcmp(rows[0],"#1 B.sav") && !strcmp(rows[1],"Browse SD card"));
		return 1;
	case 1:
		assert(refused==1);
		assert(n==2 && !strcmp(rows[0],"#1 B.sav"));
		return 0;
	case 2:
		assert(n==3 && strstr(rows[0],"In use") && strstr(rows[1],"Empty"));
		return 1;
	case 3:
		assert(strstr(title,"Slot 2") && strstr(msg,"File: B.sav") && strstr(msg,"Game: Aster"));
		assert(strstr(msg,"128 KB") && !strstr(msg,"#1") && strstr(msg,"/Import"));   /* short size; the row number only for look-alike files */
		return 0;
	default: abort();
	}
}

static void import_alert(const char *title, const char *msg, bool visible)
{
	fprintf(stderr,"import alert: %s %s\n",title,msg);
	assert(!visible && !strcmp(title,"BreadBox saves") && strstr(msg,"Saves/Import"));
	refused++;
}

static const bb_overlay_imports *slot_overlay(void)
{
	static const bb_save_slots_imports table={
		.lease_valid=bbg_lease_valid,.recover_game=bbg_recover,.receipt=bbp_slot_receipt_state,
		.dir_stat=bbg_dir_stat,.hash_mem=bbg_hash_mem,.stage=bbg_stage_file,.install=bbg_install_file,
		.recover_file=bbg_recover_file,.open_dir=bbg_open_dir,.slurp=bbg_dir_slurp,.put=bbg_put,.hash=bbg_hash,
		.stat=bbfs_stat,.mkdir=bbfs_mkdir,.rename=bbfs_rename,.unlink=bbfs_unlink,.rmdir=bbfs_rmdir,
		.list=bbfs_list,.space=bbfs_free_bytes,.fence=bbg_fence,.free=free,.format=snprintf,.path=bbp_playthrough_path,
		.alloc=malloc,.open_read=bbfs_open_read,.read=bbfs_read,.close=bbfs_close,.last_folder=&last_folder};
	static const bb_overlay_imports imp={BB_SAVE_SLOTS_ABI,sizeof table,&table};
	return &imp;
}

static int change_last_slot(const bbg_game *owner, const bbp_game *game, void *context)
{
	bool restore=*(bool *)context;
	bb_slot_manifest m;
	bb_slot_request q={.action=BB_SLOT_QUERY,.owner=owner,.game=game,.manifest_out=&m};
	assert(bb_save_slots_entry(slot_overlay(),&q)==BBG_OK);
	assert(m.slot[0].generation==(restore?0:BBP_INITIAL_GENERATION));
	assert(!m.slot[1].generation && !m.slot[2].generation);
	bb_slot_request change={.action=restore?BB_SLOT_RESTORE:BB_SLOT_REMOVE,.owner=owner,.game=game,
		.target=1,.generation=BBP_INITIAL_GENERATION,.revision=m.revision,.confirmed=true};
	assert(bb_save_slots_entry(slot_overlay(),&change)==BBG_OK);
	assert(bb_save_slots_entry(slot_overlay(),&q)==BBG_OK);
	assert(m.slot[0].generation==(restore?BBP_INITIAL_GENERATION:0));
	return 1;
}

static int import_visit(const bbg_game *owner, const bbp_game *game, void *key)
{
	assert(!strcmp(game->key,key) && !strcmp(game->progress_dir,session_folder));
	assert(!strcmp(owner->game_dir,session_folder));
	const bb_overlay_imports *imp=slot_overlay();
	bb_slot_manifest slots;
	bb_slot_request q={.action=BB_SLOT_QUERY,.owner=owner,.game=game,.manifest_out=&slots};
	assert(bb_save_slots_entry(imp,&q)==BBG_OK && slots.slot[0].generation && !slots.slot[1].generation);
	const bb_slot_picker ui={ROM,"Aster",choose_import,import_alert};
	bb_slot_request req={.action=BB_SLOT_IMPORT,.owner=owner,.game=game,.picker=&ui,.revision=slots.revision};
	assert(bb_save_slots_entry(imp,&req)==BBG_OK && !req.confirmed && !req.target && refused==1);
	assert(bb_save_slots_entry(imp,&req)==BBG_OK && req.confirmed && req.target==2);
	assert(bb_save_slots_entry(imp,&q)==BBG_OK && slots.slot[1].generation);
	return 1;
}

static void verify_import(char *key, const char *donor)
{
	assert(*session_folder && strcmp(session_folder,donor));
	for (size_t i=0;i<sizeof payload;i++) payload[i]=(unsigned char)i;
	/* Even a later flat save with B's own key and owner cannot substitute for
	 * a battery original in the seed receipt. The only choice is the inbox. */
	char id[640];
	snprintf(id,sizeof id,"%s/game.id",session_folder);
	owner_record b;
	assert(safe_read_exact(id,&b,sizeof b)==SAFE_NAME_PRESENT);
	snprintf(id,sizeof id,ROOT "/saves/gba/%s.owner",key);
	put(id,&b,sizeof b);
	BBP_FORMAT_CART_BATTERY(id,sizeof id,"gba",key);
	put(id,payload,sizeof payload);
	put(DROP_IN,payload,sizeof payload);
	last_folder=BBP_ROOT;
	assert(bbp_visit_owner(gba_saveid_earlier_saves,ROM,import_visit,key,false)==1);
	assert(import_step==4 && refused==1 && safe_verify(DROP_IN,payload,sizeof payload));
	char file[640];
	snprintf(file,sizeof file,"%s/Slot 1/Aster.sav",session_folder);
	assert(safe_verify(file,expected,sizeof expected));
	snprintf(file,sizeof file,"%s/Slot 2/Aster.sav",session_folder);
	assert(safe_verify(file,payload,sizeof payload));
	snprintf(file,sizeof file,"%s/Slot 2",donor);
	assert(access(file,F_OK)!=0 && errno==ENOENT);
}

static bool offer_old;
static const char *replace_during_confirm;
static void old_alert(const char *title, const char *msg, bool visible)
{
	assert(replace_during_confirm && !visible && !strcmp(title,"Can't import save") && strstr(msg,"changed"));
	replace_during_confirm=NULL;
}

static int choose_old(const char *title, const char *msg, const char *const *rows, int n, int lit)
{
	assert(title && msg && n && n<=6 && lit==(import_step==2));
	switch (import_step++) {
	case 0:
		assert(!strcmp(title,"Import save") && !strcmp(rows[n-1],"Browse SD card"));
		if (!offer_old) {
			assert(n==1);
			return -1;
		}
		assert(n==2 && !strcmp(rows[0],"#1 Earlier save"));
		return 0;
	case 1:
		assert(n==3 && strstr(rows[0],"In use") && strstr(rows[1],"Empty"));
		return 1;
	case 2:
		assert(strstr(title,"Slot 2") && strstr(msg,"Earlier save") && strstr(msg,"128 KB"));
		if (replace_during_confirm) put(replace_during_confirm,expected,sizeof expected);
		return 0;
	default: abort();
	}
}

static void old_pick(bb_slot_request *req, bool show)
{
	import_step=0;
	offer_old=show;
	bool copy=show && !replace_during_confirm;
	assert(bb_save_slots_entry(slot_overlay(),req)==BBG_OK);
	assert(req->confirmed==copy && import_step==(show?3u:1u));
	assert(!replace_during_confirm && (!copy || req->target==2));
}

/* The synthetic first row must not skip an inbox file at the 40-entry window boundary. */
static int old_pages(const char *title, const char *msg, const char *const *rows, int n, int lit)
{
	static bool seen[40];
	assert(!strcmp(title,"Import save") && msg && !lit && n<=6 && !strcmp(rows[n-1],"Browse SD card"));
	for (int i=0;i<n-2;i++) {
		if (++import_step==1) {
			assert(!strcmp(rows[i],"#1 Earlier save"));
			continue;
		}
		unsigned number,id;
		assert(sscanf(rows[i],"#%u file%u.sav",&number,&id)==2 && number==import_step && id<40 && !seen[id]);
		seen[id]=true;
	}
	if (!strcmp(rows[n-2],"First page")) return -1;
	assert(!strcmp(rows[n-2],"Next page") && import_step<41);
	return n-2;
}

static int old_import_visit(const bbg_game *owner, const bbp_game *game, void *ctx)
{
	char flat[512],file[700],id[512];
	const char *test=ctx;
	assert(!strcmp(game->key,session_key));
	BBP_FORMAT_CART_BATTERY(flat,sizeof flat,"gba",game->key);
	snprintf(id,sizeof id,ROOT "/saves/gba/%s.owner",game->key);
	owner_record record;
	assert(safe_read_exact(id,&record,sizeof record)==SAFE_NAME_PRESENT);
	assert(safe_read_exact(flat,payload,sizeof payload)==SAFE_NAME_PRESENT);
	assert(memcmp(expected,payload,sizeof payload));
	snprintf(file,sizeof file,"%s/Slot 1/Aster.sav",game->progress_dir);
	assert(safe_verify(file,expected,sizeof expected));
	const bb_slot_picker ui={ROM,"Aster",choose_old,old_alert};
	bb_slot_request req={.action=BB_SLOT_IMPORT,.owner=owner,.game=game,.picker=&ui};
	if (!strcmp(test,"old-import-restamped")) {
		put(flat,payload,sizeof payload);
		struct timespec times[2]={{1234567890,0},{1234567890,0}};
		assert(!utimensat(AT_FDCWD,flat,times,0));
		old_pick(&req,false);
		return 1;
	}
	if (!strcmp(test,"old-import")) old_pick(&req,false);  /* only Slot 1 advanced */
	payload[sizeof payload-1]^=1;
	put(flat,payload,sizeof payload);
	if (strcmp(test,"old-import")) {
		/* Keep a good fallback so the slot service still opens. The import must
		 * require a verified primary with this exact file, even then. */
		char backup[720];
		snprintf(file,sizeof file,"%s/" BBM_RECEIPT,game->progress_dir);
		snprintf(backup,sizeof backup,"%s.bak",file);
		assert(!rename(file,backup));
		if (!strcmp(test,"old-import-missing")) assert(bbm_write_clean_receipt(game->progress_dir));
		else {
			unsigned char receipt[12288];
			assert(safe_read_exact(backup,receipt,sizeof receipt)==SAFE_NAME_PRESENT);
			receipt[60]^=1;
			put(file,receipt,sizeof receipt);
		}
		assert(bbp_slot_receipt_state(game->progress_dir)==1);
		old_pick(&req,false);
		return 1;
	}
	put(flat,expected,sizeof expected);
	old_pick(&req,false);   /* distinct from the move but equal to Slot 1 */
	put(flat,payload,sizeof payload);
	owner_record other=record;
	other.digest[31]^=1;
	other.crc=crc32(0,other.digest,sizeof other.digest);
	put(id,&other,sizeof other);
	old_pick(&req,false);   /* another ROM's full identity under the same short key */
	put(id,&record,sizeof record);
	snprintf(file,sizeof file,"%s.tmp",flat);
	put(file,"pending",7);
	old_pick(&req,false);
	assert(!unlink(file));
	put(flat,payload,sizeof payload-1);
	old_pick(&req,false);
	put(flat,payload,sizeof payload);
	replace_during_confirm=flat;
	old_pick(&req,true);   /* a changed file cannot be committed */
	assert(safe_verify(flat,expected,sizeof expected));
	put(flat,payload,sizeof payload);
	old_pick(&req,true);
	old_pick(&req,false);   /* identical to Slot 2 */
	snprintf(file,sizeof file,"%s/Slot 1/Aster.sav",game->progress_dir);
	assert(safe_verify(file,expected,sizeof expected));
	snprintf(file,sizeof file,"%s/Slot 2/Aster.sav",game->progress_dir);
	assert(safe_verify(file,payload,sizeof payload) && safe_verify(flat,payload,sizeof payload));
	for (unsigned i=0;i<40;i++) {
		snprintf(file,sizeof file,BBP_SAVE_IMPORT_DIR "/file%u.sav",i);
		put(file,"file",4);
	}
	put_pattern(flat,sizeof payload,88);
	const bb_slot_picker pages={ROM,"Aster",old_pages,old_alert};
	req.picker=&pages;
	import_step=0;
	assert(bb_save_slots_entry(slot_overlay(),&req)==BBG_OK && !req.confirmed && import_step==41);
	return 1;
}
