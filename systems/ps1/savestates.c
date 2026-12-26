#include "bb_loading.h"
#include "bb_session_undo.h"
#include "ui_motion.h"
// Save state browser and Continue preview. See history.h for retention.
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <math.h>
#include <sys/stat.h>
#include "app_policy.h"
#include "cold_code.h"
#include "bb_save.h"
#include "ui_words.h"
#include <sys/types.h>
#include "theme.h"
#include "app_paths.h"
#include "app_log.h"
#include "platform_video.h"
#include "memory_cards.h"
#include "emu.h"
#include "savestates.h"
#include "restore_selection.h"
#include "statefile_disk.h"
#ifdef __3DS__
#include "bb_postcard_launch.h"
#include "ingame_image.h"
#endif
#include "bb_pause.h"
#include "app_input.h"
#include "ui_list.h"
#include "ui_pause.h"
#include "ui_guard.h"
#include "ui.h"
#ifdef __3DS__
#include "r15_screens.h"
static u32 states_bar_touch(const ui_button_t *bar,int n,bool r15,bool empty,int nrows,int *sel,u32 k){return r15?r15_bar_card_touch(bar,n,empty,nrows,sel,k):ui_bar_input(bar,n,k);}
#define STATES_PAPER true
#else
static u32 states_bar_touch(const ui_button_t *bar,int n,bool r15,bool empty,int nrows,int *sel,u32 k){(void)r15;(void)empty;(void)nrows;(void)sel;return ui_bar_input(bar,n,k);}
#define STATES_PAPER theme_is_room()
#endif
#include "uisound.h"
#include "libui.h"
#include "scene.h"
#include "devtools.h"
#include "safefile.h"
#include "postcard_files.h"
#include "ui_words.h"
#include "history.h"
#include "statefile.h"
#include "postcards.h"
#include "postcard_fill.h"
#include "bb_slots.h"
#include "page_turn.h"
#include "ps1_progress_paths.h"
#include <unistd.h>

#define SLOTS SLOT_COUNT   // BreadBox: twelve slots, shown 1..12 (app_policy.h, bb_slots.h); files .st0 .. .st11
_Static_assert(SLOTS == PC_SLOTS, "the board and the browser share the slot count");
#define RING 10         // the ring page: the newest automatic saves (the history keeps ten)
#define TEX 256         // texture is TEX x TEX
#include "history_thumb.h"

typedef struct {
	bool used;          // a state file exists
	bool thumb;         // ... and has a screenshot
	u32 saved;
	C3D_Tex tex;
	bool tex_ok;
	float lift, lift_v;
} slot_t;

typedef struct {
	bool saving, older;
	const char *title;
	int page;            // STATES_PAGE_*
	slot_t slot[PC_CARDS];  // Older borrows the Continue preview
 const hist_entry_t *points;
 int ring_n,ring_sel;
	C3D_Tex now;        // the paused frame: preview for saving to an empty slot
	bool now_ok;
	int sel;
	bool confirm;       // waiting for a second A (overwrite) or X (delete)
	bool confirm_delete;
	float t;
	u64 motion_tick;
} browser_t;

#define accent (theme()->accent)

static void slot_path(char *out, size_t len, const char *prefix, int slot, bool thm) { ps1_progress_slot_path(out, len, prefix, slot, thm); }

// screenshot of the paused game (needs the GPU), NULL without a picture
u16 *state_thumb_take(void)
{
	u16 *px = malloc(TW * TH * 2);
	if (px && !video_snapshot(px, TW, TH)) {
		free(px);
		px = NULL;
	}
	return px;
}

#define THM_SIZE (sizeof(thm_hdr_t) + TW * TH * 2)

static const safe_format_t thm_fmt = { THM_SIZE, sizeof(thm_hdr_t), thm_head_ok };

// a thumbnail file, crash-safe with the previous one as backup
static BB_MENU_CODE bool write_thumb(const char *path,const u16 *px,u32 saved,bool rotate)
{
 u8 *file=malloc(THM_SIZE);
 if(!file)return false;
 thm_hdr_t h={THM_MAGIC,TW,TH,saved};
 memcpy(file,&h,sizeof h);
 memcpy(file+sizeof h,px,TW*TH*2);
 bool ok=rotate?safe_write(path,&thm_fmt,file,true):safe_write_sidecar(path,file,THM_SIZE);
 free(file);
 return ok;
}
bool state_thumb_save_file(const char *path,const u16 *px)
{return write_thumb(path,px,time(NULL),true);}

bool state_thumb_save_at(const char *prefix,int slot,const u16 *px,u32 saved)
{
 char path[PATH_LEN],bak[SAFE_PATH_CAP];bool rotate=true;
 /* Picture publication can cross a clock tick. The archive uses the
  * sealed state's time, so every slot must stamp its picture with it. */
 unsigned why,stamp,id;
 slot_path(path,sizeof path,prefix,slot,false);
 if(state_file_info(path,&why,&stamp,&id))saved=stamp;
 if(slot==STATE_AUTO){
  if(safe_candidate_path(bak,path,SAFE_BACKUP) && state_file_info(bak,&why,&stamp,&id)){
   slot_path(path,sizeof path,prefix,slot,true);
   thm_hdr_t h;FILE *f=fopen(path,"rb");
   rotate=f && fread(&h,sizeof h,1,f)==1 && h.saved==stamp;
   if(f)fclose(f);
  }
 }
 slot_path(path,sizeof path,prefix,slot,true);
 return write_thumb(path,px,saved,rotate);
}
bool state_thumb_save(const char *prefix,int slot,const u16 *px)
{return state_thumb_save_at(prefix,slot,px,time(NULL));}

// thumbnail of <slot> into px (TW x TH); skip_current: only its backup (or
// an unfinished copy)
static bool thumb_read(const char *prefix, int slot, u16 *px, thm_hdr_t *h, bool skip_current)
{
	char path[PATH_LEN];
	slot_path(path, sizeof(path), prefix, slot, true);
	u8 *file = safe_load(path, &thm_fmt, skip_current ? 1u << SAFE_CURRENT : 0, NULL);
	if (!file) return false;
	memcpy(h, file, sizeof(*h));
	memcpy(px, file + sizeof(*h), TW * TH * 2);
	free(file);
	return true;
}

// the state was loaded from its backup: bring the matching thumbnail back too
void state_thumb_restore(const char *prefix, int slot)
{
	char path[PATH_LEN];
	safe_info_t info;
	slot_path(path, sizeof(path), prefix, slot, true);
	u8 *file = safe_load(path, &thm_fmt, 1u << SAFE_CURRENT, &info);
	if (file)
		safe_repair(path, &thm_fmt, file, info.from);
	free(file);
}

static bool postcard_valid(const void *data, size_t size)
{
	return state_check(data, size) == STATE_OK;
}

static safe_format_t postcard_format(void)
{
	safe_format_t fmt = emu_state_format();
	fmt.deep = postcard_valid;
	return fmt;
}

static BB_MENU_CODE bool ps1_token_equal(const states_token_t *a, const states_token_t *b)
{
	if (!a || !b || a->kind == STATES_TOKEN_NONE || a->kind != b->kind) return false;
	return a->kind == STATES_TOKEN_EMPTY || (a->source == b->source && a->present == b->present &&
		a->id == b->id && a->crc == b->crc && a->data_len == b->data_len && a->saved == b->saved);
}
BB_MENU_CODE bool state_probe(const char *prefix, int slot, u32 *saved, states_token_t *tok, bool verify_crc, u8 known_present)
{
	char path[PATH_LEN], cand[SAFE_PATH_CAP];
	safe_format_t fmt = postcard_format();
	unsigned present = known_present;
	*saved = 0; memset(tok, 0, sizeof(*tok));
	slot_path(path, sizeof(path), prefix, slot, false);
	safe_name_t names = known_present ? SAFE_NAME_PRESENT : safe_candidates(path, &present);
	if (names == SAFE_NAME_ABSENT) { tok->kind = STATES_TOKEN_EMPTY; return false; }
	if (names != SAFE_NAME_PRESENT || !present) return true;
	safe_source_t first = (safe_source_t)__builtin_ctz(present);
	bool have_first = false, single = (present & (present - 1)) == 0;
	u32 first_mtime = 0, first_crc = 0, first_len = 0;
	for (safe_source_t step = SAFE_CURRENT; step <= SAFE_TEMP; step++) {
  safe_source_t from=safe_order(step,slot==STATE_AUTO && !(present&(1u<<SAFE_CURRENT)));
		if (!(present & (1u << from)) || !safe_candidate_path(cand, path, from)) continue;
		if (from == SAFE_TEMP && (slot != STATE_AUTO || verify_crc)) {
			safe_outcome_t o = safe_check_state_copy(cand, &fmt);
			if (o != SAFE_LOADED && o != SAFE_DAMAGED)
				return known_present ? state_probe(prefix, slot, saved, tok, verify_crc, 0) : true;
			if (o == SAFE_DAMAGED && !single) continue;
		}
		FILE *f = fopen(cand, "rb"); struct stat st;
		if (!f || fstat(fileno(f), &st)) {
			if (f) fclose(f);
			return known_present ? state_probe(prefix, slot, saved, tok, verify_crc, 0) : true;
		}
		if (verify_crc || st.st_size >= 4096) (void)setvbuf(f, NULL, _IONBF, 0);
		state_trailer_t t;
		if (ps1_state_read_sealed(f, (size_t)st.st_size, &fmt, verify_crc, &t)) {
			if (!fclose(f)) {
				*saved = (u32)st.st_mtime;
				*tok = (states_token_t){ .kind = STATES_TOKEN_SEALED, .source = (u8)from,
					.present = (u8)present, .id = t.id, .crc = t.crc, .data_len = t.data_len, .saved = t.saved };
			}
			return true;
		}
		if (from == first && (slot != STATE_AUTO || verify_crc)) { first_mtime = (u32)st.st_mtime; have_first = ps1_state_raw_crc_stream(f, &first_crc, &first_len); }
		if (fclose(f)) { have_first = false; return true; }
	}
	if (have_first) {
		*saved = first_mtime;
		*tok = (states_token_t){ .kind = STATES_TOKEN_RAW, .source = (u8)first,
			.present = (u8)present, .crc = first_crc, .data_len = first_len };
	}
	return true;
}

#ifdef __3DS__
BB_MENU_CODE bool states_postcard_preview(const char *base,int card,char *path,size_t cap,
 bb_slot_info *info,states_token_t *token,uint16_t *pixels)
{
 slot_path(path,cap,base,card,false);
 u32 saved;
 bool present=state_probe(base,card,&saved,token,false,0);
 info->used=present && (token->kind==STATES_TOKEN_SEALED || token->kind==STATES_TOKEN_RAW);
 if(!info->used)return false;
 info->saved=token->saved ? token->saved : saved;
 thm_hdr_t thumb;
 /* Old numbered saves can have a separately timed picture. */
 if(pixels && thumb_read(base,card,pixels,&thumb,token->source!=SAFE_CURRENT)) {
  info->w=TW;info->h=TH;
  if(!info->saved)info->saved=thumb.saved;
 }
 return true;
}
#endif

bool state_thumb_write(const char *prefix, int slot)
{
#if defined(__3DS__) || defined(BB_QUICK_TEST)
	/* The postcard is committed even when the optional picture fails. */
	extern bool ps1_replacing_postcard;
	if (slot >= 0 && ps1_replacing_postcard) bb_session_undo = NULL;
	ps1_replacing_postcard = false;
#endif
	u16 *px = state_thumb_take();
	bool ok = px && state_thumb_save(prefix, slot, px);
	free(px);
	return ok;
}

// RGB565 image (TW x TH) into a TEX x TEX texture: 8x8 tiles, Morton order
// inside each tile
static void upload(C3D_Tex *t, const u16 *img)
{
	u16 *dst = t->data;
	memset(dst, 0, t->size);
	for (u32 y = 0; y < TH; y++) {
		u32 ty = y;
		for (u32 x = 0; x < TW; x++) {
			u32 i = (((ty >> 3) * (TEX >> 3) + (x >> 3)) << 6) |
				(x & 1) | ((ty & 1) << 1) | ((x & 2) << 1) | ((ty & 2) << 2) | ((x & 4) << 2) | ((ty & 4) << 3);
			dst[i] = img[y * TW + x];
		}
	}
	C3D_TexFlush(t);
	C3D_TexSetFilter(t, GPU_LINEAR, GPU_LINEAR);
}

static bool make_tex(C3D_Tex *t, const u16 *img)
{
	if (!C3D_TexInit(t, TEX, TEX, GPU_RGB565)) return false;
	upload(t, img);
	return true;
}



/* The numbered slots with a file in the folder (.stN, .stN.bak or .stN.tmp, in any letter case: the SD
 * card's names are not case-sensitive), in one pass over it instead of three stats per slot (each stat of a
 * name scans the whole folder on the 3DS). false: the folder could not be listed. A listing only draws: a
 * press reads its slot by name first (slot_check), and the pause card's X target is asked by name. */
static BB_MENU_CODE bool states_list_slots(const char *prefix, u32 *mask, u8 *present_out)
{
	*mask = 0;
	if (present_out)
		memset(present_out, 0, SLOTS);
	if (ps1_progress_is_routed(prefix)) return ps1_progress_list_slots(prefix, (unsigned *)mask, present_out);
	const char *slash = strrchr(prefix, '/');
	const char *base = slash ? slash + 1 : prefix;
	size_t base_len = strlen(base);
	char dir[PATH_LEN];
	snprintf(dir, sizeof(dir), "%.*s", slash ? (slash == prefix ? 1 : (int)(slash - prefix)) : 1, slash ? prefix : ".");
	DIR *d = opendir(dir);
	if (!d) return false;
	struct dirent *e;
	for (errno = 0; (e = readdir(d)); errno = 0) {
		const char *n = e->d_name, *digits = n + base_len + 3;
		if (strncasecmp(n, base, base_len) || strncasecmp(n + base_len, ".st", 3) || !*digits ||
		    (digits[0] == '0' && digits[1] >= '0' && digits[1] <= '9'))
			continue;
		size_t len = strspn(digits, "0123456789");
		if (!len || len > 2)
			continue;
		unsigned bit = !digits[len] ? (1u << SAFE_CURRENT) :
			!strcasecmp(digits + len, ".bak") ? (1u << SAFE_BACKUP) :
			!strcasecmp(digits + len, ".tmp") ? (1u << SAFE_TEMP) : 0;
		if (!bit)
			continue;
		int slot = atoi(digits);
		if (slot < SLOTS) {
			*mask |= 1u << slot;
			if (present_out)
				present_out[slot] |= (u8)bit;
		}
	}
	bool failed = errno != 0;
	closedir(d);
	return !failed;
}

/* Slot i as the board shows it, read by name: is a state there (its file, backup or an unfinished copy; an
 * SD card that cannot say counts as there), when it was saved, and its picture. The same read the board made
 * for every slot before its first frame; now one slot at a time on a reader thread (postcard_fill.c), and here
 * before a press on a slot. slot_job_read does the files, slot_job_apply puts the slot up (a texture upload). */
typedef struct { pc_fill_job job; const char *prefix; bool used, pic, verify; u32 saved, id; thm_hdr_t h; u16 *px; states_token_t token; u8 listed_present[SLOTS]; } slot_job;
static BB_MENU_CODE void slot_job_read(pc_fill_job *job)
{
	slot_job *j = (slot_job *)job;
	j->pic = false;
	j->px = NULL;
	u8 known = (!j->verify && job->card >= 0 && job->card < SLOTS) ? j->listed_present[job->card] : 0;
	int file = job->card == PC_CONTINUE ? STATE_AUTO : job->card;
 j->used = state_probe(j->prefix, file, &j->saved, &j->token, j->verify, known);
 if (file == STATE_AUTO) j->used = j->token.kind == STATES_TOKEN_SEALED && j->token.source == SAFE_CURRENT;
	if (j->used) {
		j->px = malloc(TW * TH * 2);
		j->pic = j->px && thumb_read(j->prefix, file, j->px, &j->h, false);
  if (file == STATE_AUTO) {
   j->saved = j->token.saved;
   j->pic = j->pic && j->h.saved == j->saved;
  }
	}
	// what the slot shows: used, its time, its picture's time and pixels (a press compares it, slot_check)
	u32 head[4] = { j->used, j->saved, j->pic, j->pic ? j->h.saved : 0 };
	j->id = state_crc32(head, sizeof(head), 0);
	if (j->pic)
		j->id = state_crc32(j->px, TW * TH * 2, j->id);
}

static BB_MENU_CODE void slot_job_apply(browser_t *b, slot_job *j)
{
	slot_t *s = &b->slot[j->job.card];
	if (s->tex_ok) {
		video_gpu_idle();
		C3D_TexDelete(&s->tex);
	}
	s->tex_ok = s->thumb = false;
	s->used = j->used;
	s->saved = j->saved;
	if (j->pic && make_tex(&s->tex, j->px)) {
		s->tex_ok = s->thumb = true;
		s->saved = j->h.saved;
	}
	free(j->px);
	j->px = NULL;
}

/* A started read onto its slot once it has finished; wait: now. b NULL: the board is closing, nothing is put
 * up. false: still reading. shown[slot]: what the slot now shows (slot_job_read's id). */
static BB_MENU_CODE bool slot_take(browser_t *b, slot_job *j, bool wait, u32 *shown, states_token_t *tokens)
{
	if (j->job.card < 0) return true;
	if (wait)
		pc_fill_wait(&j->job);
	else if (!pc_fill_done(&j->job))
		return false;
	if (b) {
		shown[j->job.card] = j->id;
		if (tokens)
			tokens[j->job.card] = j->token;
		slot_job_apply(b, j);
	}
	else {
		free(j->px);
		j->px = NULL;
	}
	j->job.card = -1;
	return true;
}

/* The slot the next read is for: the selected one, else the nearest unread one. -1: all read. */
static BB_MENU_CODE int slot_next(u32 unread, int sel)
{
	int best = -1, best_d = PC_CARDS;
	for (int i = 0; i < PC_CARDS; i++)
		if (unread >> i & 1) {
			int d = i > sel ? i - sel : sel - i;
			if (d < best_d) {
				best_d = d;
				best = i;
			}
		}
	return best;
}

/* After a frame: a finished read goes up and the next one starts (the selected slot first; none while a card
 * animates). */
static BB_MENU_CODE void slot_fill_step(browser_t *b, slot_job *j, u32 *unread, u32 listed, bool animating, u32 *shown, states_token_t *tokens)
{
	if (!slot_take(b, j, false, shown, tokens) || animating)
		return;
	int next = slot_next(*unread & listed, b->sel);
	if (next < 0)
		return;
	*unread &= ~(1u << next);
	pc_fill_start(&j->job, next, slot_job_read);
}

static BB_MENU_CODE void slot_refresh(browser_t *b, const char *prefix, int i, u32 *shown, states_token_t *tokens, bool verify)
{
	slot_job now = { .job = { .card = i }, .prefix = prefix, .verify = verify };
	slot_job_read(&now.job);
	shown[i] = now.id;
	tokens[i] = now.token;
	slot_job_apply(b, &now);
}

static BB_MENU_CODE bool slot_probe_matches(browser_t *b, const char *prefix, int i, u32 *k,
	u32 *shown, states_token_t *tokens, const states_token_t *want)
{
	u32 cur_saved = 0; states_token_t cur_tok;
	state_probe(prefix, i==PC_CONTINUE?STATE_AUTO:i, &cur_saved, &cur_tok, false, 0);
	if (ps1_token_equal(want, &cur_tok)) return true;
	slot_refresh(b, prefix, i, shown, tokens, false);
	b->confirm = false; *k &= ~(KEY_A | KEY_X);
	return true;
}
/* What a press on the Slots page acts on is the exact state copy shown on the slot. Opening Replace? or
 * Delete? on an already-read slot with a verified token does no SD read; actions (Load, Replace, Delete)
 * join any reader in flight and check that token directly against the copy on disk. */
static BB_MENU_CODE bool slot_check(browser_t *b, const char *prefix, u32 *unread, u32 *k, slot_job *j,
	u32 *shown, states_token_t *tokens, const states_token_t *confirm_tok)
{
	int i = b->sel;
	if (i == PC_CONTINUE) *k &= ~KEY_X;
	if (b->page != STATES_PAGE_SLOTS || !(*k & (KEY_A | KEY_X))) return false;
	bool read = !(*unread >> i & 1) && j->job.card != i;
	bool fresh = read && b->slot[i].used && tokens[i].kind != STATES_TOKEN_NONE;
	if (fresh && !b->confirm && ((b->saving && (*k & KEY_A)) || (*k & KEY_X))) return true;
	if (fresh && (*k & KEY_X) && b->confirm && b->confirm_delete && confirm_tok->kind != STATES_TOKEN_NONE) {
		slot_take(b, j, true, shown, tokens); return true;
	}
	if (fresh && ((b->saving && (*k & KEY_A) && b->confirm && !b->confirm_delete && confirm_tok->kind != STATES_TOKEN_NONE) ||
	              (!b->saving && (*k & KEY_A)))) {
		slot_take(b, j, true, shown, tokens);
		return slot_probe_matches(b, prefix, i, k, shown, tokens, b->saving ? confirm_tok : &tokens[i]);
	}
	if (j->job.card == i) {
		bool was_used = b->slot[i].used; states_token_t was_tok = tokens[i]; u32 was_id = shown[i];
		slot_take(b, j, true, shown, tokens); *unread &= ~(1u << i);
		bool same = read ? (shown[i] == was_id && ps1_token_equal(&was_tok, &tokens[i])) : b->slot[i].used == was_used;
		if (!same || (!read && !b->saving && (*k & KEY_A) && tokens[i].kind == STATES_TOKEN_NONE)) {
			if (b->confirm || (!b->saving && (*k & KEY_A))) *k &= ~(KEY_A | KEY_X);
			b->confirm = false; return true;
		}
		if ((b->saving && (*k & KEY_A) && !b->confirm) || (*k & KEY_X)) return true;
		return slot_probe_matches(b, prefix, i, k, shown, tokens, (b->saving && b->confirm) ? confirm_tok : &tokens[i]);
	}
	slot_take(b, j, true, shown, tokens);
	slot_job now = { .job = { .card = i }, .prefix = prefix };
	slot_job_read(&now.job); *unread &= ~(1u << i);
	bool same = read ? (now.id == shown[i] && ps1_token_equal(&tokens[i], &now.token)) : now.used == b->slot[i].used;
	if (same && read) { free(now.px); return true; }
	shown[i] = now.id; tokens[i] = now.token; slot_job_apply(b, &now);
	if (!same || (!read && !b->saving && (*k & KEY_A) && now.token.kind == STATES_TOKEN_NONE)) {
		if (b->confirm || (!b->saving && (*k & KEY_A))) *k &= ~(KEY_A | KEY_X);
		b->confirm = false;
	}
	return true;
}

/* Where loading opens, trunk's rule: the last slot used this session if it holds a save, else the newest
 * (equal dates: the first; a slot with no date counts as oldest). The board opens on its first listed slot and
 * moves there once every listed slot is read, unless the player pressed or touched anything first. */
static BB_MENU_CODE int slot_newest(const browser_t *b, int open)
{
	if (b->slot[open].used) return open;
	int best = -1;
	for (int i = 0; i < PC_CARDS; i++)
		if (b->slot[i].used && (best < 0 || b->slot[i].saved > b->slot[best].saved))
			best = i;
	return best < 0 ? open : best;
}

/* The board's first frame: the listing, the paused frame (saving) and the page it opens on. The slots'
 * files are read after the board is up (slot_next, slot_check); a listed slot is drawn used until then.
 * Returns the listed slots. */
static BB_MENU_CODE u32 board_open(browser_t *b, const char *prefix, u8 *present_out)
{
	(void)state_crc32(NULL, 0, 0);   // initialize CRC table on menu thread before reader starts
	u32 listed;
	if (!states_list_slots(prefix, &listed, present_out)) {
		listed = (1u << SLOTS) - 1u;   // unlisted: every slot is read by name, as before
		if (present_out)
			memset(present_out, 0, SLOTS);
	}
	for (int i = 0; i < SLOTS; i++)
		b->slot[i].used = listed >> i & 1;
	if (b->saving) {
		u16 *px = malloc(TW * TH * 2);
		if (px && video_snapshot(px, TW, TH))
			b->now_ok = make_tex(&b->now, px);
		free(px);
	}
	if (!b->saving && !b->slot[b->sel].used)   // loading: start on the first listed slot (dates come with the reads)
		for (int i = SLOTS - 1; i >= 0; i--)
			if (b->slot[i].used)
				b->sel = i;
	return listed;
}

static void release(browser_t *b)
{
	for (int i = 0; i < PC_CARDS; i++) {
		if (b->slot[i].tex_ok) C3D_TexDelete(&b->slot[i].tex);
	}
	if (b->now_ok) C3D_TexDelete(&b->now);
}

// X X on a slot: it goes into the ring, so Undo in the pause menu brings it back
states_deleted_t states_deleted;
static time_t postcard_saved(const char *path)
{
	unsigned reason, saved = 0, id;
	state_file_info(path, &reason, &saved, &id);
	return saved;
}
static const char states_stale_load_osd[] BB_MENU_CONST = "That postcard changed. Open Load again to see it.";
const char states_stale_save_osd[] BB_MENU_CONST = "That postcard changed. Open Save again to replace it.";
static const char states_repaired_osd[] BB_MENU_CONST = "That save was damaged: loaded its backup and repaired the file";
static const char states_repaired_fail_osd[] BB_MENU_TEXT_CONST = "That save was damaged: loaded its backup, could not fix the file";
static const char states_restarted_osd[] BB_MENU_CONST = "That save is damaged: the game was restarted";
static const char states_other_disc_osd[] BB_MENU_CONST = "That save is for a disc that is not part of this game here";
static const char states_nomem_osd[] BB_MENU_CONST = "Not enough memory to load a postcard";
static const char states_empty_osd[] BB_MENU_CONST = "Postcard %d is empty";
const char states_gone_osd[] BB_MENU_CONST = "That postcard is gone";
static const char states_version_osd[] BB_MENU_CONST = "That save is from an incompatible version";
static const char states_damaged_osd[] BB_MENU_CONST = "That save is damaged and has no good backup";

BB_MENU_CODE bool states_token_matches_buf(const void *data, size_t size, safe_source_t source, const states_token_t *expected)
{
	if (!expected || expected->kind == STATES_TOKEN_NONE || !data || source != expected->source)
		return false;
	state_trailer_t t;
	bool crc_ok = false;
	bool has = state_trailer_read(data, size, &crc_ok, &t);
	if (expected->kind == STATES_TOKEN_SEALED)
		return has && crc_ok && (t.flags & STATE_SEALED) &&
			t.id == expected->id && t.crc == expected->crc &&
			t.data_len == expected->data_len && t.saved == expected->saved;
	if (expected->kind == STATES_TOKEN_RAW)
		return !(has && (t.flags & STATE_SEALED)) && (u32)size == expected->data_len &&
			state_crc32(data, size, 0) == expected->crc;
	return false;
}

static BB_MENU_CODE const char *repair_loaded_backup(const char *path, int slot,
	const safe_format_t *format, const void *data, safe_source_t source)
{
	bool fixed = safe_repair(path, format, data, source);
	const char *dot = strrchr(path, ps1_progress_is_routed(path) ? '/' : '.');
	if (slot >= -1 && dot) {
		char prefix[PATH_LEN];
		snprintf(prefix, sizeof(prefix), "%.*s", (int)(dot - path), path);
		state_thumb_restore(prefix, slot);
	}
	return fixed ? states_repaired_osd : states_repaired_fail_osd;
}

/* The copy the board's token names is there and is that one, from its trailer alone: no state block is held. */
static BB_MENU_CODE bool states_target_there(const char *path, const states_token_t *expected)
{
	char cand[SAFE_PATH_CAP]; unsigned reason, saved, id;
	if (!safe_candidate_path(cand, path, expected->source)) return false;
	if (expected->kind != STATES_TOKEN_SEALED) return access(cand, F_OK) == 0;
	return state_file_info(cand, &reason, &saved, &id) && id == expected->id && saved == expected->saved;
}

static bool older_pending BB_LATE_BSS;
BB_MENU_CODE bool states_load_expected(const char *path, int slot, bool archive_pending, const states_token_t *expected,
	bool (*take_undo)(void *), void *undo_ctx, bool *kept_out,
	bool (*unserialize)(const void *, size_t), const char **alert_out, const char **osd_out, bool *partly_out)
{
	bool card_launch=false;
#if defined(__3DS__) || defined(BB_CARD_POSTCARD_TEST)
	if (!expected && slot>=0) {
		const bb_postcard_launch *pick=bb_card_postcards_initial(true);
		if (pick) {
			*partly_out=false;*alert_out=NULL;*osd_out=states_stale_load_osd;
			if (slot!=pick->card || !bb_card_postcards_match(pick,path))return false;
			expected=&pick->token.ps1;
			card_launch=true;
		}
	}
#endif
	safe_format_t fmt = emu_prepare_state_load();
	safe_info_t info;
	unsigned skip = older_pending ? (1u<<SAFE_BACKUP)|(1u<<SAFE_TEMP) : 0;
	bool ok = false, found = false, version = false, changed = false, no_memory = false, other_disc = false;
	if (kept_out) *kept_out = false;
	*partly_out = false; *alert_out = *osd_out = NULL;
#if defined(__3DS__) || defined(BB_BACKUP_RESTORE_TEST)
 if (!expected && slot < 0 && !ps1_restore_ready(path,&skip)) return false;
#endif
	if (expected && take_undo && kept_out && states_target_there(path, expected)) *kept_out = take_undo(undo_ctx);   // the safety copy comes first and frees its block: on an Old 3DS only one state block fits, so the target is read after it
	for (;;) {
		void *buf = safe_load(path, &fmt, skip, &info);
		found |= info.rejected; no_memory |= info.failed;
		if (!buf) break;
		found = true; skip |= (2u << info.from) - 1;
		if (expected) {
			state_result_t chk = state_check(buf, fmt.size);
			if (chk != STATE_OK) { version |= chk == STATE_VERSION; free(buf); continue; }
			if (!states_token_matches_buf(buf, fmt.size, info.from, expected)) { free(buf); *osd_out = states_stale_load_osd; return false; }   // changed meanwhile: the safety copy stays, one extra
		}
		ok = unserialize(buf, fmt.size);
		if (!ok) {
			version |= state_last_result == STATE_VERSION;
			changed |= state_last_result == STATE_PARTLY;
			other_disc |= state_last_result == STATE_OTHER_DISC;
			free(buf);
			if (expected || changed || other_disc) break;
			continue;
		}
		if (!card_launch && info.from != SAFE_CURRENT && !archive_pending)
			*alert_out = repair_loaded_backup(path, slot, &fmt, buf, info.from);
		free(buf); break;
	}
	if (slot == STATE_AUTO) bb_save_continue_held = !ok || archive_pending;
	if (card_launch && ok) {
		char prefix[PATH_LEN];
		const char *leaf=strrchr(path,ps1_progress_is_routed(path)?'/':'.');
		if (leaf && leaf-path<(int)sizeof(prefix)) {
			snprintf(prefix,sizeof(prefix),"%.*s",(int)(leaf-path),path);
			const char *group=strrchr(prefix,'/');
			bb_save_continue_held=history_archive_pending(PS1_RING_GROUP(prefix,group?group+1:prefix));
		}
	} else if (older_pending) {
		older_pending=false;
		if(ok)bb_save_continue_held=false;
	}
	if (ok) {
#if defined(__3DS__) || defined(BB_QUICK_TEST)
		/* Includes restores from history. Quick re-arms only after success. */
		bb_session_undo = NULL;
#endif
		return true;
	}
	*partly_out = changed;
	if (changed) *alert_out = states_restarted_osd;
	else if (other_disc) *alert_out = states_other_disc_osd;
	else if (no_memory) *osd_out = states_nomem_osd;
	else if (!found) *osd_out = expected ? states_stale_load_osd : slot >= 0 ? states_empty_osd : states_gone_osd;
	else if (version) *osd_out = states_version_osd;
	else *alert_out = states_damaged_osd;
	return false;
}

static BB_MENU_CODE bool ps1_token_matches(const char *source_path, const void *data, size_t size,
	safe_source_t selected, unsigned present, const void *exp_ptr)
{
	const states_token_t *exp = exp_ptr;
	if (!exp || exp->kind == STATES_TOKEN_NONE)
		return false;
	if (!source_path)
		return exp->kind == STATES_TOKEN_EMPTY;
	if (exp->source != selected || exp->present != present)
		return false;
	if (data)
		return states_token_matches_buf(data, size, selected, exp);
	if (exp->kind == STATES_TOKEN_SEALED) {
		FILE *f = fopen(source_path, "rb"); struct stat st; state_trailer_t t;
		safe_format_t fmt = emu_state_format();
		bool ok = f && !fstat(fileno(f), &st) && ps1_state_read_sealed(f, (size_t)st.st_size, &fmt, true, &t) &&
			t.id == exp->id && t.crc == exp->crc && t.data_len == exp->data_len && t.saved == exp->saved;
		if (f && fclose(f)) ok = false;
		return ok;
	}
	if (exp->kind != STATES_TOKEN_RAW)
		return false;
	u32 rcrc = 0, rlen = 0;
	return ps1_state_raw_crc(source_path, &rcrc, &rlen) && rcrc == exp->crc && rlen == exp->data_len;
}
static const postcard_metadata postcard_meta = {.saved = postcard_saved, .matches = ps1_token_matches};
bool states_slot_used(const char *path)
{
	return postcard_present(path);
}

/* The pause card's used slots and its X target, the first free slot (emu.c menu_scan), from one listing
 * per call. A listed slot counts as used. An unlisted one is asked by name (states_slot_used) until the first
 * free slot is found: a file the listing missed, or a name the SD card cannot answer for, is used, so X never
 * writes over a postcard the listing left out. Unlisted slots after it count as free. No listing: every slot
 * by name, as before. Nothing is kept between calls. */
static BB_MENU_CODE void count_postcards(const char *prefix, int *used, int *free_card)
{
	u32 listed;
	bool have = states_list_slots(prefix, &listed, NULL);
	*used = 0;
	*free_card = -1;
	for (int i = 0; i < SLOTS; i++) {
		bool in = have && (listed >> i & 1);
		if (!in && (!have || *free_card < 0)) {
			char path[PATH_LEN];
			slot_path(path, sizeof(path), prefix, i, false);
			in = states_slot_used(path);
		}
		if (in)
			(*used)++;
		else if (*free_card < 0)
			*free_card = i;
	}
}

/* Frozen Pause checks for a nonzero Load source count, and compares the
 * count before and after X. Include the Backups page on both sides of that
 * comparison. The first free postcard and the board listing stay exact. */
BB_MENU_CODE void states_slots_scan(const char *prefix,int *used,int *free_card)
{
 count_postcards(prefix,used,free_card);
 (*used)++;
}

int states_backup_slot(const char *path, const char *group, hist_entry_t *entry)
{
	safe_format_t fmt = postcard_format();
	char ext[16];
	postcard_change change = postcard_archive(path, &fmt, group, ps1_progress_slot_ring_ext(path, ext), HIST_SAVE, &postcard_meta, false);
	if (change.result == POSTCARD_MISSING) return 0;
	if (change.result != POSTCARD_KEPT) return -1;
	*entry = change.entry;
	return 1;
}

BB_MENU_CODE int states_backup_slot_expected(const char *path, const char *group, hist_entry_t *entry, const states_token_t *expected)
{
	if (!expected) return states_backup_slot(path, group, entry);
	safe_format_t fmt = postcard_format();
	char ext[16];
	postcard_change change = postcard_archive_expected(path, &fmt, group, ps1_progress_slot_ring_ext(path, ext), HIST_SAVE, &postcard_meta, false, expected);
	if (change.result == POSTCARD_MISSING) return 0;
	if (change.result == POSTCARD_STALE) return -2;
	if (change.result != POSTCARD_KEPT) return -1;
	*entry = change.entry;
	return 1;
}

int states_swap_slot(const char *path, const char *thumb, const char *group, const hist_entry_t *entry, hist_entry_t *moved)
{
	unsigned present;
	if (!history_can_swap(path, group, entry, &present)) return -1;
	char ext[16];
	if (present && !history_adopt_sparing(group, HIST_SAVE, ps1_progress_slot_ring_ext(path, ext), path, thumb, postcard_saved(path), moved, entry->path)) return -1;   // the chosen entry is not the one a full ring drops for it
	if (history_take(entry, path)) return present != 0;
	if (present) history_take(moved, path);
	return -1;
}

bool states_undo_delete(const char *path, const char *group, bool redo, hist_entry_t *entry)
{
	safe_format_t fmt = postcard_format();
	if (!redo) {
		postcard_result result = postcard_restore(path, entry);
		if (result == POSTCARD_KEPT) return true;
		if (result != POSTCARD_MISSING && result != POSTCARD_OCCUPIED)
			ui_confirm_ok(UI_PC_RESTORE_TITLE, UI_PC_CHECK_SD, true);
		return false;
	}
	char ext[16];
	postcard_change change = postcard_archive(path, &fmt, group, ps1_progress_slot_ring_ext(path, ext), HIST_DELETE, &postcard_meta, true);
	if (change.result != POSTCARD_KEPT) {
		if (change.result != POSTCARD_MISSING) ui_confirm_ok(UI_PC_DELETE_TITLE, UI_PC_CHECK_SD, true);
		return false;
	}
	*entry = change.entry;
	return true;
}

states_deleted_t states_find_deleted(const char *group)
{
	states_deleted_t deleted = {0};
	unsigned slot;
	char prefix[PATH_LEN];
	if (ps1_progress_active_dir()) { deleted.done = ps1_progress_find_deleted(group, &deleted.entry, &deleted.slot); return deleted; }
	if (bbp_path(prefix, sizeof(prefix), BBP_STATE_BASE, BBP_LOOSE(group), 0, NULL) < (int)sizeof(prefix) &&
	    postcard_last_deleted(group, prefix, ".st", &deleted.entry, &slot) && slot < SLOTS) {
		deleted.done = true;
		deleted.slot = (int)slot;
	}
	return deleted;
}

typedef struct {
	bb_later_task task;
	char prefix[PATH_LEN];
	safe_format_t format;
	int slot;
	states_token_t expected;
	postcard_change change;
} ps1_delete_job;
static const char deleting_postcard[] BB_MENU_CONST = "Deleting...";
static BB_MENU_CODE __attribute__((optimize("Os"), noinline)) void ps1_delete_run(void *arg)
{
	ps1_delete_job *j = arg;
	char path[PATH_LEN], ext[8];
	const char *game = ps1_progress_ring_group(j->prefix);
	slot_path(path, sizeof(path), j->prefix, j->slot, false);
	snprintf(ext, sizeof(ext), ".st%d", j->slot);
	j->change = postcard_archive_expected(path, &j->format, game, ext, HIST_DELETE, &postcard_meta, true, &j->expected);
}

// ---------------------------------------------------------------- drawing

static void draw_tex(C3D_Tex *t, float x, float y, float w, float h, float z); /* rendered by the shared savestates component */

static void draw_preview(C3D_Tex *t, int sel, const char *empty, const char *line); /* rendered by the shared savestates component */

static void draw_top(void *ud); /* rendered by the shared savestates component */
#define STATES_BAR_MAX 5

static pc_view slot_view;
static int states_bar(const browser_t *b, ui_button_t *out)
{
 if(!b->older)return pc_bar_build(out,b->saving,b->confirm,b->slot[b->sel].used,b->sel!=PC_CONTINUE,slot_view.can_backups);
 out[0]=(ui_button_t){KEY_B,"Back",UI_ICON_BACK,false};
 out[1]=(ui_button_t){KEY_A,"Load",UI_ICON_LOAD,false};
 return 2;
}

// The Slots page is the shared postcard board (postcards.h); this browser
// owns the slot textures, the view only points at them.
static int slot_tossed = -1;
static BB_MENU_CODE __attribute__((optimize("Os"), noinline)) bool ps1_delete_step(browser_t *b, const char *prefix, ps1_delete_job *del, bool *deleting, u32 *shown, states_token_t *tokens)
{
	if (!bb_later_done(&del->task)) return false;
	*deleting = false; slot_view.notice = NULL;
	if (del->change.result == POSTCARD_KEPT) { states_deleted = (states_deleted_t){ true, del->slot, del->change.entry }; slot_tossed = del->slot; pc_animate(&slot_view, PC_ANIM_TOSS, del->slot); }
	else if (del->change.result == POSTCARD_STALE) slot_refresh(b, prefix, del->slot, shown, tokens, true);
	else if (del->change.result != POSTCARD_MISSING) ui_confirm_ok(UI_PC_DELETE_TITLE, UI_PC_CHECK_SD, true);
	return true;
}
static BB_MENU_CODE __attribute__((optimize("Os"), noinline)) void ps1_delete_start(ps1_delete_job *del, bool *deleting, const char *prefix, int slot, const states_token_t *tok)
{
	if (strlen(prefix) >= sizeof(del->prefix)) return;
	del->task = (bb_later_task){ .fn = ps1_delete_run, .arg = del };
	strcpy(del->prefix, prefix);
	del->format = postcard_format();
	del->slot = slot;
	del->expected = *tok;
	*deleting = true; slot_view.notice = deleting_postcard; slot_view.notice_t = 2.5f;
	bb_later_do(BB_JOB_PS1_DELETE, &del->task);
}
static void view_sync(browser_t *b)
{
 pc_view *v=&slot_view;
 for(int i=0;i<PC_CARDS;i++) {
  pc_card *c=&v->card[i];slot_t *s=&b->slot[i];
  if(i==slot_tossed)continue;   // keeps its picture until it has landed
  c->used=s->used;c->saved=s->saved;c->tex=s->tex_ok?&s->tex:NULL;c->tw=TW;c->th=TH;
 }
 v->now.tex=b->now_ok?&b->now:NULL;v->now.tw=TW;v->now.th=TH;
 v->sel=b->sel;v->confirm_replace=b->confirm && !b->confirm_delete;v->confirm_delete=b->confirm && b->confirm_delete;
 v->nbar=states_bar(b,v->bar);
}
static flist_t state_list;
static const char *state_label(int row,void *ud)
{ return history_ring_tag(((browser_t *)ud)->points[row].kind); }
static const char *state_value(int row,void *ud)
{
 static char when[40];
 history_age_text(when,sizeof when,((browser_t *)ud)->points[row].when);
 return when;
}
static void draw_bottom(void *ud); /* rendered by the shared savestates component */

// ---------------------------------------------------------------- run

// A here goes back into the game (a load, a save, an older moment): that one dims; the rest are menus.
static bool pick_plays(const browser_t *b)
{
	const slot_t *s = &b->slot[b->sel];
	return b->saving ? !s->used || (b->confirm && !b->confirm_delete) : s->used;
}
static void slot_confirm(browser_t *board, ui_guard_t *guard, bool deleting)
{
	ui_page_navigate(PAGE_POSTCARD_INLINE);
	board->confirm = true; board->confirm_delete = deleting;
	ui_guard_arm(guard, 0);
}
#include "older_picker.inc"

/* The frozen runner accepts a non-numbered target through ring_restore.
 * Only the live, sealed point may use this route, never a recovery sibling. */
static BB_MENU_CODE backup_result continue_pick(backup_request *r,const states_token_t *token)
{
 if(bb_save_continue_held || token->kind!=STATES_TOKEN_SEALED || token->source!=SAFE_CURRENT ||
    strlen(r->current)>=sizeof r->choice->path)return BACKUP_POSTCARDS;
 *r->choice=(hist_entry_t){.when=token->saved};
 strcpy(r->choice->path,r->current);
 return BACKUP_STATE;
}
int states_run(bool saving, const char *prefix, const char *title, int *slot, states_pick_t *pick)
{
#ifdef __3DS__
	if (!bb_ingame_image_acquire()) return -1;
#endif
	if(!saving && pick->page==STATES_PAGE_RING) {
		int r = ps1_older(prefix,pick);
#ifdef __3DS__
		bb_ingame_image_release_ref();
#endif
		return r;
	}
	static browser_t b;
 memset(&state_list,0,sizeof(state_list));
	memset(&b, 0, sizeof(b));
	b.saving = saving;
	b.title = title;
	b.page = STATES_PAGE_SLOTS;
	b.sel = (*slot >= 0 && *slot < SLOTS) ? *slot : 0;
	const int open_sel = b.sel;
	bool settle = !saving;   // loading: one move to the newest once the dates are read, until the first press or touch
	unsigned linear_before = (unsigned)(linearSpaceFree() / 1024);

	ps1_delete_job del = { 0 };
	slot_job job = { .job = { .card = -1, .toss_state = &del.task.state }, .prefix = prefix };
	u32 listed = board_open(&b, prefix, job.listed_present), unread = (1u << SLOTS) - 1u;   // no slot read yet
	u32 shown[PC_CARDS] = { 0 };
	states_token_t tokens[PC_CARDS], confirm_tok = { 0 };
	memset(tokens, 0, sizeof(tokens));
	pc_fill_guard(&job.job);   // Home, sleep and exit wait for a read in flight
 bool resume=!saving && !bb_save_continue_held;
 if(resume){listed|=1u<<PC_CONTINUE;unread|=1u<<PC_CONTINUE;}
 pc_open(&slot_view,saving,resume,title,"PS1");slot_tossed=-1;
 slot_view.can_backups=!saving && backup_open(NULL)==BACKUP_READY;

 u64 postcard_tick=svcGetSystemTick();
 {int used=0;for(int i=0;i<SLOTS;i++)used+=b.slot[i].used;
  log_printf("pause: PS1 %s board, %d of %d slots used, linear free %uK -> %uK (the slot pictures took %uK)\n",saving?"save":"load",used,SLOTS,
   linear_before,(unsigned)(linearSpaceFree()/1024),linear_before-(unsigned)(linearSpaceFree()/1024));}

	int result = -1; bool deleting = false;
	ui_guard_t guard = {0};   // Replace? and Toss?: the second press waits UI_GUARD_DESTRUCTIVE_TICKS from the question's first drawn frame
	while (aptMainLoop()) {
		if (dev_tick(true) || dev_ui_pending()) break;
		input_poll();
		u32 edges = input_keys_down();
		u32 k = 0;
		if (!deleting) { slot_view.nbar = states_bar(&b, slot_view.bar); k = pc_bar_keys(&slot_view, edges); }
		if (edges || (input_keys_held() & (KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT | KEY_CPAD_UP | KEY_CPAD_DOWN | KEY_CPAD_LEFT | KEY_CPAD_RIGHT)))
			settle = false;   // the player is choosing: the board never moves the selection after this
		if (deleting) {
			if (ps1_delete_step(&b, prefix, &del, &deleting, shown, tokens)) postcard_tick = svcGetSystemTick();
		} else {
			int before = b.sel; slot_view.sel = b.sel;
			bool hit = !pc_animating(&slot_view) && pc_input(&slot_view, &k);
			b.sel = slot_view.sel;
			if (hit) k |= KEY_A;
			if (before != b.sel) { b.confirm = false; settle = false; }
		}
		if (b.confirm) k = ui_guard_keys(k, ui_guard_age(&guard, ui_motion_clock()), UI_GUARD_DESTRUCTIVE_TICKS);   /* guard touch after it becomes KEY_A */
		bool checked = !deleting && slot_check(&b, prefix, &unread, &k, &job, shown, tokens, &confirm_tok);
		k = ui_swap_keys(k, pick_plays(&b)?KEY_A:UI_SWAP_MENU);
		if (!deleting && !checked) slot_check(&b, prefix, &unread, &k, &job, shown, tokens, &confirm_tok);

  bool current=b.sel==PC_CONTINUE && b.slot[b.sel].used && (k&KEY_A);
  if(!deleting && !b.confirm && !pc_animating(&slot_view) && (current || (slot_view.can_backups && (k&KEY_R)))){
   slot_take(&b,&job,true,shown,tokens);
   char path[PATH_LEN];
   slot_path(path,sizeof path,prefix,STATE_AUTO,false);
   backup_request request={ps1_progress_ring_group(prefix),path,ps1_older_probe,true,&pick->entry,&job.job.suspended,0,ps1_history_picture};
   backup_result action=current?continue_pick(&request,tokens+b.sel):backup_open(&request);
   if(action==BACKUP_BACK)break;
   if(action==BACKUP_UNAVAILABLE)slot_view.can_backups=false;
   if(action==BACKUP_STATE || action==BACKUP_GAME){
    bool game=action==BACKUP_GAME;
    ps1_backup_context(&request);
    if(ps1_restore_backup(game,&pick->entry)){
     pick->page=result=game?STATES_PAGE_CARDS:STATES_PAGE_RING;
     if(!game){sfx_now(SFX_LOAD);sfx_card_closes();}
     break;
    }
    if(aptShouldClose())break;
    ui_page_navigate(PAGE_POSTCARDS_PREV);
   }
   postcard_tick=svcGetSystemTick();
   k=0;
  }
		if (k & KEY_B) { if (!b.confirm) break; b.confirm = false; k = 0; }
  if(!deleting){
   bool picked=(k&KEY_A)!=0;
			slot_t *s = &b.slot[b.sel];
			if (picked && saving) {
				if (s->used && !(b.confirm && !b.confirm_delete)) {
					slot_confirm(&b, &guard, false);
					confirm_tok = tokens[b.sel];
					sfx_play(SFX_MOVE);
				} else {
					pick->token = (b.confirm && !b.confirm_delete) ? confirm_tok : tokens[b.sel];
					result = STATES_PAGE_SLOTS; sfx_now(SFX_SAVE); sfx_card_closes(); break;
				}
			} else if (picked && s->used && b.sel!=PC_CONTINUE) {
				pick->token = tokens[b.sel];
				result = STATES_PAGE_SLOTS; sfx_now(SFX_LOAD); sfx_card_closes(); break;
			} else if (picked) sfx_cancel();
			if ((k & KEY_X) && s->used && b.sel!=PC_CONTINUE) {
				if (b.confirm && b.confirm_delete) {
					b.confirm = false;
					ps1_delete_start(&del, &deleting, prefix, b.sel, &confirm_tok);
				} else {
					slot_confirm(&b, &guard, true);
					confirm_tok = tokens[b.sel];
					sfx_play(SFX_MOVE);
				}
			}
		}
		if (aptShouldClose()) break;   // a question above ended because the app is closing: cleanup now, no more GPU work
		if (settle && !(unread & listed) && job.job.card < 0 && !deleting && !b.confirm && !pc_animating(&slot_view)) {
			settle = false; b.sel = slot_newest(&b, open_sel);
		}
		u64 tick = svcGetSystemTick();
		view_sync(&b);
		if (deleting) { slot_view.nbar = 0; slot_view.notice_t = 2.5f; }
		pc_tick(&slot_view, (float)(tick - postcard_tick) / SYSCLOCK_ARM11);
		postcard_tick = tick;
		if (slot_tossed >= 0 && !pc_animating(&slot_view)) {
			slot_t *gone = &b.slot[slot_tossed];
			if (gone->tex_ok) { video_gpu_idle(); C3D_TexDelete(&gone->tex); }
			memset(gone, 0, sizeof(*gone)); pc_card_clear(&slot_view.card[slot_tossed]); listed &= ~(1u << slot_tossed); unread |= 1u << slot_tossed; job.listed_present[slot_tossed] = 0; tokens[slot_tossed] = (states_token_t){ .kind = STATES_TOKEN_EMPTY }; slot_tossed = -1; view_sync(&b);
		}
		ui_pause_frame(); ui_begin();
		ui_page_present(false, draw_top, draw_bottom, &b);   // the board covers the game
		if (!deleting) slot_fill_step(&b, &job, &unread, listed, pc_animating(&slot_view), shown, tokens);   // after the frame
	}
	if (deleting) {
		bb_save_settle();
		if (del.change.result == POSTCARD_KEPT) states_deleted = (states_deleted_t){ true, del.slot, del.change.entry };
	}
	slot_take(NULL, &job, true, shown, NULL);   // a read still going: done before the board goes
	pc_fill_unguard();
	*slot = b.sel==PC_CONTINUE?open_sel:b.sel;
 if(slot_tossed>=0){slot_t *gone=&b.slot[slot_tossed];if(gone->tex_ok && gspHasGpuRight()){video_gpu_idle();C3D_TexDelete(&gone->tex);}memset(gone,0,sizeof(*gone));slot_tossed=-1;}
 pc_close(&slot_view);
	release(&b);
#ifdef __3DS__
	bb_ingame_image_release_ref();
#endif
	return result;
}

typedef struct { C3D_Tex tex; bool tex_ok, older; u32 saved; const char *title, *note; } resume_t;
static void resume_top(void *ud); /* shared presentation */
static void resume_bottom(void *ud); /* shared presentation */

static BB_MENU_CODE bool state_at_resume(const char *prefix, int slot, u32 *saved)
{
	states_token_t token;
	const char *game = strrchr(prefix, '/');
	bb_save_continue_held = state_probe(prefix, slot, saved, &token, false, 0) ||
	                        history_archive_pending(PS1_RING_GROUP(prefix, game ? game + 1 : prefix));
	return bb_save_continue_held;
}

// B and app close keep the Continue point. Y opens Older when there are backups.
int states_resume_prompt(const char *prefix, const char *title, const char *note)
{
	static resume_t r;
	memset(&r, 0, sizeof(r));
	r.note = note;
	r.title = title;
	if (!state_at_resume(prefix, STATE_AUTO, &r.saved)) return RESUME_NONE;
#ifdef __3DS__
	if (!bb_ingame_image_acquire()) return RESUME_BACK;
#endif
	r.older=ps1_older(prefix,NULL)>0;
	u16 *px = malloc(TW * TH * 2);
	thm_hdr_t h;
	if (px && thumb_read(prefix, STATE_AUTO, px, &h, false)) {
		r.tex_ok = make_tex(&r.tex, px);
		r.saved = h.saved;
	}
	free(px);
	if (!ui_question_turn_pending(PAGE_OLDER_BACK)) ui_page_navigate(PAGE_CONTINUE_OPEN);
	bb_loading_pause(true);
	int resume = RESUME_BACK;   // closed while asking: nothing chosen
	while (aptMainLoop()) {
		dev_tick_keys();
		input_poll();
		u32 k = states_bar_touch(bb_continue_bar, BB_CONTINUE_BUTTONS(r.older), true, r.note != NULL, 0, NULL, input_keys_down());
		k = ui_question_swap_keys(k, KEY_A);   // a press counts only once the card was seen (question_press.c)
		int answer = bb_continue_input(k, r.older);   // B: back to the shelf, never a fresh start
		if (answer == BB_CONTINUE_YES) { resume = RESUME_CONTINUE; break; }
		if (answer == BB_CONTINUE_OVER) { resume = RESUME_START; break; }
		if (answer == BB_CONTINUE_OLDER) { resume = RESUME_OLDER; break; }
		if (answer == BB_CONTINUE_BACK) break;
		ui_pause_frame();
		ui_begin();
		ui_page_present(false, resume_top, resume_bottom, &r);
	}
	if (r.tex_ok) C3D_TexDelete(&r.tex);
	if (resume == RESUME_BACK && aptMainLoop()) ui_page_navigate(PAGE_CONTINUE_BACK);
	else if (resume == RESUME_OLDER && aptMainLoop()) ui_page_navigate(PAGE_OLDER_OPEN);
	else if (resume == RESUME_CONTINUE || resume == RESUME_START) ui_page_game_started();
	bb_loading_pause(false);
#ifdef __3DS__
	bb_ingame_image_release_ref();
#endif
	return resume;
}

// ---------------------------------------------------------------- main menu

// Worker variant: do not drain all backup reads after cancellation. File I/O
// itself cannot be interrupted, so check before each read and between copies.
static bool thumb_read_cancel(const char *prefix,u16 *px,thm_hdr_t *h,bool (*cancel)(void *),void *arg)
{
 char base[PATH_LEN],path[PATH_LEN+8];
 static const char *const suffix[]={"",".bak",".tmp"};
 slot_path(base,sizeof(base),prefix,STATE_AUTO,true);
 for(unsigned i=0;i<3;i++) {
  if(cancel(arg))return false;
  snprintf(path,sizeof(path),"%s%s",base,suffix[i]);FILE *f=fopen(path,"rb");
  if(!f)continue;
  struct stat st;
  bool ok=!cancel(arg) && !fstat(fileno(f),&st) && st.st_size==THM_SIZE;
  if(ok)ok=!cancel(arg) && fread(h,sizeof(*h),1,f)==1 && thm_head_ok(h);
  for(size_t off=0;ok && off<TW*TH*2;off+=4096) {
   size_t n=TW*TH*2-off;if(n>4096)n=4096;
   ok=!cancel(arg) && fread((u8 *)px+off,1,n,f)==n;
  }
  fclose(f);
  if(ok)return true;
 }
 return false;
}
// CPU-only snapshot read. Cancellation is checked between SD operations; the
// caller owns pixels and publishes them before creating a texture on the UI.
bool states_auto_read(const char *prefix, u32 *saved, u16 *px, bool *picture,
                      bool (*cancel)(void *), void *arg)
{
 char path[PATH_LEN], candidate[PATH_LEN + 8];struct stat st;
 static const char *const suffix[]={"",".bak",".tmp"};
 *saved=0;*picture=false;
 slot_path(path,sizeof(path),prefix,STATE_AUTO,false);
 bool present=false;
 for(unsigned i=0;i<3;i++){
  if(cancel && cancel(arg))return false;
  snprintf(candidate,sizeof(candidate),"%s%s",path,suffix[i]);
  if(!stat(candidate,&st)){present=true;break;}
 }
 if(!present || (cancel && cancel(arg)))return false;
 thm_hdr_t h;
 if(px && (cancel?thumb_read_cancel(prefix,px,&h,cancel,arg):thumb_read(prefix,STATE_AUTO,px,&h,false))) {*picture=true;*saved=h.saved;}
 return !(cancel && cancel(arg));
}
bool states_auto_texture(C3D_Tex *tex,const u16 *px) {return make_tex(tex,px);}

bool states_auto_available(const char *prefix,u32 *saved)
{
 u32 ignored;bool picture;
 return states_auto_read(prefix,saved?saved:&ignored,NULL,&picture,NULL,NULL);
}

bool states_auto_peek(const char *prefix, u32 *saved, C3D_Tex *tex, bool *tex_ok)
{
 bb_save_settle();
 u16 *px=malloc(TW*TH*2);bool picture=false;
 bool ok=states_auto_read(prefix,saved,px,&picture,NULL,NULL);
 *tex_ok=picture && states_auto_texture(tex,px);free(px);return ok;
}

void states_thumb_draw(C3D_Tex *t, float x, float y, float w, float h, float z)
{
	draw_tex(t, x, y, w, h, z);
}

#include "components/savestates.inc"
