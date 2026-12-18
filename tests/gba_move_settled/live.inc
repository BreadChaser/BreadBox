/* Real selection, profile, battery and state services. Only the core's RAM and serialization are fixtures. */
#include "bb_save.h"
#include "bb_controls.h"
#include "bb_gen_internal.h"
#include "bb_slot_wire.h"
#include "bb_slots.h"
#include "gba_saveid_record.h"
static unsigned char ram[131072], expected[sizeof ram];
static unsigned cut, owner_steps, questions;
static bool stop_committed;
static _Thread_local bool watch_move, fail_move_alloc, fail_proof;
static _Thread_local void *request;
void *__real_malloc(size_t n);
void __real_free(void *p);
void *__wrap_malloc(size_t n)
{
	/* One path, cartridge and two counters. Fail only the optional move request. */
	if (!watch_move || n!=512+sizeof(gba_cart_id)+2*sizeof(unsigned)) return __real_malloc(n);
	assert(!request);
	if (fail_move_alloc) { fail_move_alloc=false; return NULL; }
	return request=__real_malloc(n);
}
void __wrap_free(void *p)
{
	if (watch_move && p==request) request=NULL;
	__real_free(p);
}
bbp_legacy_result __real_bbp_legacy_saves(const bbp_game *,size_t);
bbp_legacy_result __wrap_bbp_legacy_saves(const bbp_game *games,size_t n)
{
	if (!fail_proof) return __real_bbp_legacy_saves(games,n);
	assert(request);
	fail_proof=false;
	return BBP_LEGACY_UNREADABLE;
}
static char session_key[GBA_ID_LEN], session_folder[512], battery[512], base[512];
bool breadbox_import_busy(void) { return false; }
void log_printf(const char *fmt, ...) { (void)fmt; }
static size_t core_size(void) { return 16; }
static bool core_save(void *p, size_t n, size_t *used) { memset(p, 73, n); *used = n; return true; }
static bb_state_result core_load(const void *p, size_t n, bool keep)
{ (void)p; (void)n; (void)keep; return BB_STATE_OK; }
static bool core_ram(void **p, size_t *n) { *p = ram; *n = sizeof ram; return true; }
static const bb_save_ops ops = {.state_size=core_size,.state_save=core_save,.state_load=core_load,.battery=core_ram,
	.state_magic="BBGBAST1",.state_owner=gba_saveid_owner,.protect_continue=true,.battery_fill=0xff};
static const bb_shell_ops shell = {.progress_folder=gba_saveid_progress_folder};
static const bb_system_t system_gba = {.id="gba",.shell=&shell,.save=&ops};
bool gba_launch_step(unsigned step)
{
	if (cut == 1 && step == GBA_STEP_OWNER && ++owner_steps == 2) _exit(41);
	return true;
}
bool gba_legacy_copy_progress(unsigned done, unsigned total)
{
	(void)total;
	if (cut == 2 && done) _exit(42);
	return true;
}
int __real_renameat2(int, const char *, int, const char *, unsigned);
int __wrap_renameat2(int a, const char *old, int b, const char *next, unsigned flags)
{
	int r = __real_renameat2(a, old, b, next, flags);
	if (!r && stop_committed && strstr(next, "-next")) closing = true;
	return r;
}
static bbm_legacy_choice choose_older(const bbm_legacy_choice_info *info, void *context)
{ (void)info; (void)context; questions++; return BBM_CHOICE_USE_OLDER; }

static void begin_game(const char *key, const unsigned char *want)
{
	gba_cart_id cart;
	assert(gba_cart_identify(rom_path, &cart));
	make_parents(ROOT "/states/gba/fixture");
	gba_saveid_route_scope(session_folder, sizeof session_folder);
	assert(gba_saveid_open(rom_path, session_key) && !strcmp(key, session_key));
	const unsigned char *owner = gba_saveid_session_owner(session_key);
	assert(owner && !memcmp(owner, cart.digest, sizeof cart.digest));
	BBP_FORMAT_CART_BATTERY(battery, sizeof battery, "gba", session_key);
	BBP_FORMAT_CART_STATE_BASE(base, sizeof base, "gba", session_key);
	bb_save_config cfg = {.system=&system_gba,.key=session_key,.history_key=session_key,.battery_path=battery,
		.state_base=base,.verified_owner=owner,.identity=crc32(0,cart.header,sizeof cart.header),.content_bytes=cart.size};
	char error[256] = {0};
	memset(ram, 0xcc, sizeof ram);
	if (!bb_save_begin(&cfg, error, sizeof error)) { fprintf(stderr,"save begin: %s\n",error); abort(); }
	if (want) assert(!memcmp(ram, want, sizeof ram));
}
static void end_game(void)
{
	assert(bb_save_end(false));
	bb_save_settle();
	assert(!bb_save_final_failed());
	gba_saveid_close();
	gba_saveid_route_scope(NULL, 0);
	bbp_session_end();
}

static void slot_two(const char *folder)
{
	unsigned char wire[WIRE_BYTES]={0};
	char file[640];
	snprintf(file,sizeof file,"%s/game.id",folder);
	owner_record record;
	assert(safe_read_exact(file, &record, sizeof record) == SAFE_NAME_PRESENT);
	memcpy(wire,"BBSLOTS3",8);
	wire[8]=1;wire[12]=2;wire[16]=sizeof record;
	memcpy(wire+17,&record,sizeof record);
	wire[HEADER_BYTES]=1;wire[HEADER_BYTES+RECORD_BYTES]=2;wire[WIRE_ACTIVE]=2;
	uint32_t crc=crc32(0,wire,WIRE_BYTES-4);
	memcpy(wire+WIRE_BYTES-4,&crc,4);
	snprintf(file,sizeof file,"%s/Slots.ini",folder);
	put(file,wire,sizeof wire);
	unsigned char owned[4+sizeof record]={2};
	memcpy(owned+4,&record,sizeof record);
	snprintf(file,sizeof file,"%s/Slot 2/.slot-owner",folder);
	put(file,owned,sizeof owned);
	snprintf(file,sizeof file,"%s/Slot 2/Aster.sav",folder);
	memset(expected,55,sizeof expected);
	put(file,expected,sizeof expected);
	assert(bbm_battery_seal_write(file));
}

typedef struct { const char *folder; unsigned number; } launch_slot;
static int verify_active(const bbg_game *owner, const bbp_game *game, void *context)
{
	launch_slot *want=context;
	assert(!strcmp(game->progress_dir,want->folder));
	bb_slot_manifest slots;
	unsigned number=0;
	uint32_t generation=0;
	assert(bb_slot_read(owner,&number,&generation,&slots)==BBG_OK && number==want->number);
	assert(!bbp_launch_verified(game->progress_dir,BBG_OK,number,generation));
	return 1;
}

/* A shelf hint and even the launch's sampled check can miss an edit between windows.
 * Give the slot preflight a real answer for A. Only the full cartridge check may pick a writable owner. */
static void swap_between_windows(char *folder)
{
	gba_cart_id a, hint;
	struct stat st;
	assert(gba_cart_identify(ROM,&a) && !stat(ROM,&st));
	gba_cart_remember(ROM,&a);
	assert(gba_cart_cached(ROM,&hint) && !memcmp(a.digest,hint.digest,sizeof a.digest));
	assert(!rename(ROM,ROOT "/trash-a.gba"));
	write_rom(ROM,"S000",7);
	int fd=open(ROM,O_WRONLY);
	assert(fd>=0 && pwrite(fd,"B",1,0x2500)==1 && !close(fd));
	struct timespec times[]={st.st_atim,st.st_mtim};
	assert(!utimensat(AT_FDCWD,ROM,times,0));
	assert(gba_cart_cached_for_launch(ROM,&hint) && !memcmp(a.digest,hint.digest,sizeof a.digest));
	if (!folder) return;
	bbp_launch_begin(0);
	assert(bbp_visit_owner(gba_saveid_earlier_saves,ROM,verify_active,&(launch_slot){folder,2},false)==1);
}

static void no_move_memory(const char *key)
{
	char file[640];
	snprintf(file,sizeof file,ROOT "/saves/gba/%s.sav",key);
	assert(safe_read_exact(file,expected,sizeof expected)==SAFE_NAME_PRESENT);
	watch_move=fail_move_alloc=true;
	begin_game(key,expected);
	assert(!fail_move_alloc && !request && !*session_folder);
	memset(expected,83,sizeof expected);
	memcpy(ram,expected,sizeof ram);
	assert(bb_save_queue());
	end_game();
	gba_saveid_session_move();
	assert(!game_folder_exists(file,sizeof file));
	begin_game(key,expected);
	assert(request && !*session_folder);
	end_game();
	gba_saveid_session_move();
	assert(!request && game_folder_exists(file,sizeof file));
	watch_move=false;
	begin_game(key,expected);
	assert(*session_folder);
	end_game();
}

#include "import.inc"

static bbg_result recover_slots(const bbg_game *owner, const bbp_game *game)
{
	bb_slot_request req={.action=BB_SLOT_RECOVER,.owner=owner,.game=game};
	return bb_save_slots_entry(slot_overlay(),&req);
}

static void replace_after_remove(const char *akey, const char *a_folder)
{
	char file[700],bkey[GBA_ID_LEN];
	bool restore=false;
	assert(bbp_visit_owner(gba_saveid_earlier_saves,ROM,change_last_slot,&restore,false)==1);
	assert(!rename(ROM,ROOT "/trash-a.gba"));
	write_rom(ROM,"S000",9);
	gba_cart_id b;
	assert(gba_cart_identify(ROM,&b));
	gba_saveid_key(&b,bkey);
	assert(strcmp(akey,bkey));
	take_snapshot();
	walk(a_folder,true);
	unsigned char manifest[WIRE_BYTES];
	snprintf(file,sizeof file,"%s/Slots.ini",a_folder);
	assert(safe_read_exact(file,manifest,sizeof manifest)==SAFE_NAME_PRESENT);
	put(file,manifest,sizeof manifest-1);
	assert(!launch_at(ROM,session_folder,sizeof session_folder));
	put(file,manifest,sizeof manifest);
	bbp_launch_begin(0);
	begin_game(bkey,NULL);
	assert(*session_folder && strcmp(session_folder,a_folder));
	snprintf(file,sizeof file,"%s/Slot 1",session_folder);
	struct stat st;
	assert(!stat(file,&st) && S_ISDIR(st.st_mode));
	for (size_t i=0;i<sizeof ram;i++) assert(ram[i]==0xcc);   /* core RAM untouched */
	assert(!bb_save_continue_present(BB_SLOT_CONTINUE) && !bb_save_slots_present());
	end_game();
	bbp_launch_end();
	check_untouched();
	assert(!rename(ROM,ROOT "/trash-b.gba") && !rename(ROOT "/trash-a.gba",ROM));
	restore=true;
	assert(bbp_visit_owner(gba_saveid_earlier_saves,ROM,change_last_slot,&restore,false)==1);
	bbp_launch_begin(0);
	assert(bbp_visit_owner(gba_saveid_earlier_saves,ROM,verify_active,&(launch_slot){a_folder,1},false)==1);
	begin_game(akey,expected);
	assert(!strcmp(session_folder,a_folder) && bb_save_continue_present(BB_SLOT_CONTINUE) && bb_save_slots_present());
	end_game();
	bbp_launch_end();
}

static int replacement(const char *test, const char *akey)
{
	fprintf(stderr,"live save service: %s\n",test);
	static const bbm_cards cards={.ask=choose_older};
	bbm_set_cards(&cards);
	static const bbp_slot_ops slot_ops={.recover=recover_slots};
	bbp_set_slot_ops(&slot_ops);
	bool cached=!strcmp(test,"replacement-cached"), second=cached || !strcmp(test,"replacement-slot");
	bool controls=!strcmp(test,"replacement-controls"), flat=!strcmp(test,"replacement-flat");
	bool fails=!strcmp(test,"replacement-failure");
	unsigned stop=!strcmp(test,"replacement-owner-cut")?1:!strcmp(test,"replacement-import-cut")?2:0;
	bool own=stop || !strcmp(test,"replacement-old-battery");
	char file[700], a_folder[512], bkey[GBA_ID_LEN], bfull[GBA_ID_LEN];
	if (!flat) gba_saveid_session_move();
	if (controls) assert(gba_saveid_move_path(ROM)==0);
	begin_game(akey,NULL);
	strcpy(a_folder,session_folder);
	assert(flat == !a_folder[0]);
	memset(expected,87,sizeof expected);
	memcpy(ram,expected,sizeof ram);
	assert(bb_save_queue());
	assert(bb_save_state(0,true));
	assert(bb_save_state(BB_SLOT_CONTINUE,true));
	end_game();
	if (!strcmp(test,"replacement-removed")) {
		replace_after_remove(akey,a_folder);
		return 0;
	}
	if (second) slot_two(a_folder);
	char clock[660];
	if (flat) snprintf(clock,sizeof clock,ROOT "/saves/gba/%s.rtc",akey);
	else snprintf(clock,sizeof clock,"%s/Slot %d/Aster.rtc",a_folder,second?2:1);
	put(clock,"clock-source",12);
	if (cached || *sampled) swap_between_windows(cached?a_folder:NULL);
	else {
		assert(!rename(ROM,ROOT "/trash-a.gba"));
		write_rom(ROM,"S000",9);
	}
	bool importing=!strcmp(test,"replacement-import-save");
	if (importing) {
		int fd=open(ROM,O_WRONLY);
		assert(fd>=0 && pwrite(fd,"FLASH1M_V",9,512)==9 && !close(fd));
	}
	gba_cart_id b;
	assert(gba_cart_identify(ROM,&b));
	gba_saveid_key(&b,bkey);
	assert(strcmp(akey,bkey));
	if (*sampled) {
		gba_saveid_header(b.header,b.sample,bfull);
		assert(!strcmp(bfull+3,sampled+3));
	}
	gba_saveid_header(b.header,b.crc,bfull);
	if (own) {
		snprintf(file,sizeof file,ROOT "/saves/gba/%s.sav",bfull);
		put_pattern(file,sizeof expected,31);
		assert(safe_read_exact(file,expected,sizeof expected)==SAFE_NAME_PRESENT);
		snprintf(file,sizeof file,ROOT "/saves/gba/%s.rtc",bfull);
		put_pattern(file,12,7);
		snprintf(file,sizeof file,"%s\n",bfull);
		put(ROOT "/saves/gba/B.id",file,strlen(file));
	}
	if (controls) {
		snprintf(file,sizeof file,ROOT "/games/gba/%s-controls.ini",bkey);
		put(file,"a=2\n",4);
	}
	take_snapshot();
	if (!flat) walk(a_folder,true);
	if (stop) {
		pid_t child=fork();
		assert(child>=0);
		if (!child) { cut=stop; (void)launch_at(ROM,file,sizeof file); _exit(99); }
		int status;
		assert(waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==40+(int)stop);
		assert(gba_saveid_owner(bkey,ram) && !memcmp(ram,b.digest,sizeof b.digest));
		assert(!gba_legacy_complete(bkey));
		check_untouched();
	}
	if (!strcmp(test,"replacement-seal")) {
		snprintf(file,sizeof file,"%s/Slot 1/Aster.sav",a_folder);
		put_pattern(file,sizeof expected,99);  /* a complete but unsealed write */
		assert(!launch_at(ROM,session_folder,sizeof session_folder));
		assert(!gba_saveid_owner(bkey,ram));
		assert(gba_saveid_progress_route(ROM,&b,session_folder,sizeof session_folder,false)==BBP_ROUTE_LEGACY);
		put(file,expected,sizeof expected);
		check_untouched();
	}
	if (!strcmp(test,"replacement-proof-error")) {
		watch_move=fail_proof=true;
		assert(!launch_at(ROM,file,sizeof file) && !fail_proof && !request);
		unsigned polls=stop_polls;
		gba_saveid_session_move();
		assert(stop_polls==polls && !gba_saveid_owner(bkey,ram));
		check_untouched();
		watch_move=false;
	}
	if (fails) {
		free_cap=1;
		assert(!launch_at(ROM,file,sizeof file));
		free_cap=0;
		assert(!gba_saveid_owner(bkey,ram));
		assert(gba_saveid_progress_route(ROM,&b,file,sizeof file,false)==BBP_ROUTE_LEGACY);
		check_untouched();
	}
	for (int i=0;i<3;i++) {
		begin_game(bkey,expected);
		assert(own == !session_folder[0]);
		if (cached) assert(strcmp(session_folder,a_folder));
		assert(!bb_save_continue_present(BB_SLOT_CONTINUE) && !bb_save_slots_present());
		if (!own) {
			snprintf(file,sizeof file,"%s/Slot 1/Aster.rtc",session_folder);
			assert(safe_verify(file,"clock-source",12));
		}
		if (controls) {
			bbp_game game={.system="gba",.key=session_key,.progress_dir=session_folder};
			uint32_t keys[BB_CONTROL_BUTTONS]={1,2};
			bb_controls c;
			bb_controls_open_game(&c,&game,BB_OLD,keys,false);
			assert(c.profile.value[0]==2);
		}
		if (!i && importing) {
			end_game();
			verify_import(bkey, a_folder);
			assert(!questions);
			check_untouched();
			return 0;
		}
		if (!i) {
			memset(expected,88,sizeof expected);
			memcpy(ram,expected,sizeof ram);
			assert(bb_save_queue());
		}
		end_game();
		if (!i && cached) bbp_launch_end();
		assert(!questions);
		if (!i && controls) {
			snprintf(file,sizeof file,ROOT "/games/gba/%s-controls.ini",bkey);
			put(file,"a=3\n",4);  /* a later flat edit must not displace the active save or mapping */
			take_snapshot();
			walk(a_folder,true);
		}
		check_untouched();
	}
	if (strstr(test,"replacement-backup-") || strstr(test,"replacement-id-")) {
		assert(!rename(ROM,ROOT "/trash-b.gba") && !rename(ROOT "/trash-a.gba",ROM));
		memset(expected,87,sizeof expected);
		begin_game(akey,expected);
		assert(!strcmp(session_folder,a_folder) && bb_save_continue_present(BB_SLOT_CONTINUE) && bb_save_slots_present());
		check_untouched();
		end_game();
	}
	return 0;
}
