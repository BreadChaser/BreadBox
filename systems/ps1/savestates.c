#include "ui_motion.h"
// Save state browser. Every state keeps a screenshot of the moment it was
// saved (<game>.stN.thm next to <game>.stN). The bottom screen shows the ten
// slots as a grid of thumbnails; the top screen shows the selected one large
// with the time it was saved. Loading has two more pages (L/R): the save
// backups' ring of automatic saves (same grid) and the memory card copies
// (a list), see history.h.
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
#include "bb_pause.h"
#include "app_input.h"
#include "ui_list.h"
#include "ui_pause.h"
#include "ui_guard.h"
#include "ui.h"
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
#include <unistd.h>

#define SLOTS SLOT_COUNT   // BreadBox: twelve slots, shown 1..12 (app_policy.h, bb_slots.h); files .st0 .. .st11
_Static_assert(SLOTS == PC_SLOTS, "the board and the browser share the slot count");
#define RING 10         // the ring page: the newest automatic saves (the history keeps ten)
#define TW 256          // thumbnail size, 4:3
#define TH 192
#define TEX 256         // texture is TEX x TEX
#define THM_MAGIC 0x48543350   // "P3TH"

typedef struct {
	u32 magic;
	u16 w, h;
	u32 saved;          // seconds since 1970, 3DS clock
} thm_hdr_t;

typedef struct {
	bool used;          // a state file exists
	bool thumb;         // ... and has a screenshot
	u32 saved;
	C3D_Tex tex;
	bool tex_ok;
	float lift, lift_v;
} slot_t;

#define CARD_ROWS 6
#define CARD_COPIES (2 * (1 + HIST_CARD_DAYS + HIST_CARD_PINS))

typedef struct {
	hist_entry_t e;
	int card;            // cards_backup_group() index
	const char *label;
} card_copy_t;

typedef struct {
	bool saving;
	const char *title;
	int page;            // STATES_PAGE_*
	slot_t slot[SLOTS];
	slot_t ring[SLOTS];  // the ring page: the newest automatic saves
	hist_entry_t ring_e[SLOTS];
	int ring_n, ring_sel;
	card_copy_t *cards;  // CARD_COPIES, on the heap while the browser is open
	int cards_n, card_sel, card_top, card_saves;   // saves on the selected copy
	C3D_Tex now;        // the paused frame: preview for saving to an empty slot
	bool now_ok;
	int sel;
	bool confirm;       // waiting for a second A (overwrite) or X (delete)
	bool confirm_delete;
	float t;
	u64 motion_tick;
} browser_t;

#define accent (theme()->accent)

// ---------------------------------------------------------------- files

// slot STATE_AUTO is the auto-save made on exit (".sta")
static void slot_path(char *out, size_t len, const char *prefix, int slot, bool thm)
{
	if (slot == STATE_AUTO)
		snprintf(out, len, "%s.sta%s", prefix, thm ? ".thm" : "");
	else
		snprintf(out, len, "%s.st%d%s", prefix, slot, thm ? ".thm" : "");
}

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

static bool thm_head_ok(const void *head)
{
	thm_hdr_t h;
	memcpy(&h, head, sizeof(h));
	return h.magic == THM_MAGIC && h.w == TW && h.h == TH;
}
static const safe_format_t thm_fmt = { THM_SIZE, sizeof(thm_hdr_t), thm_head_ok };

// a thumbnail file, crash-safe with the previous one as backup
bool state_thumb_save_file(const char *path, const u16 *px)
{
	u8 *file = malloc(THM_SIZE);
	if (!file)
		return false;
	thm_hdr_t h = { THM_MAGIC, TW, TH, (u32)time(NULL) };
	memcpy(file, &h, sizeof(h));
	memcpy(file + sizeof(h), px, TW * TH * 2);
	bool ok = safe_write(path, &thm_fmt, file, true);
	free(file);
	return ok;
}

// ... saved next to state <slot>
// a picture saved later than it was taken (the Continue point after a game, bb_later): its
// time is the moment of the save, not of the write
bool state_thumb_save_at(const char *prefix, int slot, const u16 *px, u32 saved)
{
	char path[PATH_LEN];
	slot_path(path, sizeof(path), prefix, slot, true);
	u8 *file = malloc(THM_SIZE);
	if (!file)
		return false;
	thm_hdr_t h = { THM_MAGIC, TW, TH, saved };
	memcpy(file, &h, sizeof(h));
	memcpy(file + sizeof(h), px, TW * TH * 2);
	bool ok = safe_write(path, &thm_fmt, file, true);
	free(file);
	return ok;
}

bool state_thumb_save(const char *prefix, int slot, const u16 *px)
{
	char path[PATH_LEN];
	slot_path(path, sizeof(path), prefix, slot, true);
	return state_thumb_save_file(path, px);
}

// thumbnail of <slot> into px (TW x TH); skip_current: only its backup (or
// an unfinished copy)
static bool thumb_read(const char *prefix, int slot, u16 *px, thm_hdr_t *h, bool skip_current)
{
	char path[PATH_LEN];
	slot_path(path, sizeof(path), prefix, slot, true);
	u8 *file = safe_load(path, &thm_fmt, skip_current ? 1u << SAFE_CURRENT : 0, NULL);
	if (!file)
		return false;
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
static BB_MENU_CODE bool ps1_stream_crc(FILE *f, size_t n, u32 *crc_out)
{
	u8 small[4096], *buf = n > sizeof(small) ? malloc(32768) : NULL;
	size_t cap = buf ? 32768 : sizeof(small);
	if (!buf) buf = small;
	u32 crc = 0; bool ok = fseek(f, 0, SEEK_SET) == 0;
	while (ok && n) {
		size_t k = n < cap ? n : cap;
		if (fread(buf, 1, k, f) != k) ok = false;
		else { crc = state_crc32(buf, k, crc); n -= k; }
	}
	if (buf != small) free(buf);
	if (ok) *crc_out = crc;
	return ok;
}
static BB_MENU_CODE bool ps1_raw_crc_fp(FILE *f, u32 *crc_out, u32 *len_out)
{
	u8 small[4096], *buf = malloc(32768);
	size_t cap = buf ? 32768 : sizeof(small), total = 0, n;
	if (!buf) buf = small;
	u32 crc = 0; bool ok = fseek(f, 0, SEEK_SET) == 0;
	while (ok && (n = fread(buf, 1, cap, f)) > 0) { crc = state_crc32(buf, n, crc); total += n; if (n < cap) break; }
	if (ferror(f)) ok = false;
	if (buf != small) free(buf);
	if (ok) { *crc_out = crc; *len_out = (u32)total; }
	return ok;
}
static BB_MENU_CODE bool ps1_raw_crc(const char *path, u32 *crc_out, u32 *len_out)
{
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	bool ok = ps1_raw_crc_fp(f, crc_out, len_out);
	if (fclose(f)) ok = false;
	return ok;
}
static BB_MENU_CODE bool ps1_sealed_from_fp(FILE *f, size_t file_size, const safe_format_t *fmt,
	bool verify_crc, state_trailer_t *out)
{
	u8 head[32]; state_trailer_t t;
	if (file_size != fmt->size || file_size < sizeof(head) + sizeof(t)) return false;
	if (fseek(f, 0, SEEK_SET) != 0 || fread(head, 1, sizeof(head), f) != sizeof(head) || (fmt->valid && !fmt->valid(head))) return false;
	if (fseek(f, -(long)sizeof(t), SEEK_END) != 0 || fread(&t, sizeof(t), 1, f) != 1) return false;
	if (memcmp(t.magic, "PSX3Dsv1", 8) || t.version != 1 || !(t.flags & STATE_SEALED) ||
	    t.data_len > file_size - sizeof(t) || t.disc[sizeof(t.disc) - 1]) return false;
	if (verify_crc) {
		u32 dcrc = 0;
		if (!ps1_stream_crc(f, t.data_len, &dcrc) || state_crc32(&t, offsetof(state_trailer_t, crc), dcrc) != t.crc) return false;
	}
	*out = t; return true;
}

static BB_MENU_CODE bool state_probe(const char *prefix, int slot, u32 *saved, states_token_t *tok, bool verify_crc, u8 known_present)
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
	for (safe_source_t from = SAFE_CURRENT; from <= SAFE_TEMP; from++) {
		if (!(present & (1u << from)) || !safe_candidate_path(cand, path, from)) continue;
		if (from == SAFE_TEMP) {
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
		state_trailer_t t;
		if (ps1_sealed_from_fp(f, (size_t)st.st_size, &fmt, verify_crc, &t)) {
			if (!fclose(f)) {
				*saved = (u32)st.st_mtime;
				*tok = (states_token_t){ .kind = STATES_TOKEN_SEALED, .source = (u8)from,
					.present = (u8)present, .id = t.id, .crc = t.crc, .data_len = t.data_len, .saved = t.saved };
			}
			return true;
		}
		if (from == first) { first_mtime = (u32)st.st_mtime; have_first = ps1_raw_crc_fp(f, &first_crc, &first_len); }
		if (fclose(f)) { have_first = false; return true; }
	}
	if (have_first) {
		*saved = first_mtime;
		*tok = (states_token_t){ .kind = STATES_TOKEN_RAW, .source = (u8)first,
			.present = (u8)present, .crc = first_crc, .data_len = first_len };
	}
	return true;
}

// saved time of a state: its file, else its backup, else a good unfinished
// copy (a first save cut off before it was put in place)
static bool state_stat(const char *prefix, int slot, u32 *saved)
{
	states_token_t tok;
	return state_probe(prefix, slot, saved, &tok, false, 0);
}

bool state_thumb_write(const char *prefix, int slot)
{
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
	if (!C3D_TexInit(t, TEX, TEX, GPU_RGB565))
		return false;
	upload(t, img);
	return true;
}

static void card_select(browser_t *b);

/* The numbered slots with a file in the folder (.stN, .stN.bak or .stN.tmp, in any letter case: the SD
 * card's names are not case-sensitive), in one pass over it instead of three stats per slot (each stat of a
 * name scans the whole folder on the 3DS). false: the folder could not be listed. A listing only draws: a
 * press reads its slot by name first (slot_check), and the pause card's X target is asked by name. */
static BB_MENU_CODE bool states_list_slots(const char *prefix, u32 *mask, u8 *present_out)
{
	*mask = 0;
	if (present_out)
		memset(present_out, 0, SLOTS);
	const char *slash = strrchr(prefix, '/');
	const char *base = slash ? slash + 1 : prefix;
	size_t base_len = strlen(base);
	char dir[PATH_LEN];
	snprintf(dir, sizeof(dir), "%.*s", slash ? (slash == prefix ? 1 : (int)(slash - prefix)) : 1, slash ? prefix : ".");
	DIR *d = opendir(dir);
	if (!d)
		return false;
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
	j->used = state_probe(j->prefix, job->card, &j->saved, &j->token, j->verify, known);
	if (j->used) {
		j->px = malloc(TW * TH * 2);
		j->pic = j->px && thumb_read(j->prefix, job->card, j->px, &j->h, false);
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
	if (j->job.card < 0)
		return true;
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
	int best = -1, best_d = SLOTS;
	for (int i = 0; i < SLOTS; i++)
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
	state_probe(prefix, i, &cur_saved, &cur_tok, false, 0);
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

// the ring: <backups>/<game>/, the game being the prefix's file name; read when its page first opens
static BB_MENU_CODE void ring_load(browser_t *b, const char *prefix, bool *loaded)
{
	if (*loaded)
		return;
	*loaded = true;
	const char *game = strrchr(prefix, '/');
	game = game ? game + 1 : prefix;
	b->ring_n = history_list(game, false, b->ring_e, RING);
	u16 *px = b->ring_n > 0 ? malloc(TW * TH * 2) : NULL;
	for (int i = 0; i < b->ring_n; i++) {
		slot_t *s = &b->ring[i];
		char thm[620];
		s->used = true;
		s->saved = (u32)b->ring_e[i].when;
		snprintf(thm, sizeof(thm), "%s.thm", b->ring_e[i].path);
		u8 *file = px && b->ring_e[i].thumb ? safe_load(thm, &thm_fmt, 0, NULL) : NULL;
		if (file) {
			memcpy(px, file + sizeof(thm_hdr_t), TW * TH * 2);
			s->tex_ok = s->thumb = make_tex(&s->tex, px);
			free(file);
		}
	}
	free(px);
}

// the memory cards' copies, newest first per card; read when their page first opens
static BB_MENU_CODE void cards_load(browser_t *b, bool *loaded)
{
	if (*loaded)
		return;
	*loaded = true;
	char group[PATH_LEN], ext[16];
	const char *label;
	hist_entry_t *list = malloc(CARD_COPIES * sizeof(*list));
	b->cards = malloc(CARD_COPIES * sizeof(*b->cards));
	for (int c = 0; list && b->cards && cards_backup_group(c, group, sizeof(group), ext, sizeof(ext), &label); c++) {
		int n = history_list(group, true, list, CARD_COPIES);
		for (int i = 0; i < n && b->cards_n < CARD_COPIES; i++)
			if (!strcmp(list[i].ext, ext))
				b->cards[b->cards_n++] = (card_copy_t){ list[i], c, label };
	}
	free(list);
	card_select(b);
}

/* Where loading opens, trunk's rule: the last slot used this session if it holds a save, else the newest
 * (equal dates: the first; a slot with no date counts as oldest). The board opens on its first listed slot and
 * moves there once every listed slot is read, unless the player pressed or touched anything first. */
static BB_MENU_CODE int slot_newest(const browser_t *b, int open)
{
	if (b->slot[open].used)
		return open;
	int best = -1;
	for (int i = 0; i < SLOTS; i++)
		if (b->slot[i].used && (best < 0 || b->slot[i].saved > b->slot[best].saved))
			best = i;
	return best < 0 ? open : best;
}

/* The board's first frame: the listing, the paused frame (saving) and the page it opens on. The slots'
 * files are read after the board is up (slot_next, slot_check); a listed slot is drawn used until then.
 * Returns the listed slots. */
static BB_MENU_CODE u32 board_open(browser_t *b, const char *prefix, bool *ring_loaded, bool *cards_loaded, u8 *present_out)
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
	} else if (b->page == STATES_PAGE_RING)
		ring_load(b, prefix, ring_loaded);
	else if (b->page == STATES_PAGE_CARDS)
		cards_load(b, cards_loaded);
	if (!b->saving && !b->slot[b->sel].used)   // loading: start on the first listed slot (dates come with the reads)
		for (int i = SLOTS - 1; i >= 0; i--)
			if (b->slot[i].used)
				b->sel = i;
	return listed;
}

static void release(browser_t *b)
{
	for (int i = 0; i < SLOTS; i++) {
		if (b->slot[i].tex_ok)
			C3D_TexDelete(&b->slot[i].tex);
		if (b->ring[i].tex_ok)
			C3D_TexDelete(&b->ring[i].tex);
	}
	if (b->now_ok)
		C3D_TexDelete(&b->now);
	free(b->cards);
	b->cards = NULL;
}

// ---------------------------------------------------------------- backups

static const char *ring_tag(hist_kind_t k)
{
	static const char *const tag[] = { [HIST_TIMER] = "Timer", [HIST_EXIT] = "Exit", [HIST_LOAD] = "Load",
		[HIST_SAVE] = "Save", [HIST_RESET] = "Reset", [HIST_START] = "Start", [HIST_DELETE] = "Delete",
		[HIST_RESTORE] = "Undo" };
	return k <= HIST_RESTORE ? tag[k] : "";
}

// why an automatic save exists, in words
static void ring_why(char *out, size_t len, const hist_entry_t *e)
{
	int slot = e->ext[0] && e->ext[1] == 's' && e->ext[2] == 't' && e->ext[3] >= '0' && e->ext[3] <= '9' ? e->ext[3] - '0' : -1;
	switch (e->kind) {
	case HIST_TIMER: snprintf(out, len, "Auto-saved while you played"); break;
	case HIST_EXIT: snprintf(out, len, "Taken when you left the game"); break;
	case HIST_LOAD: snprintf(out, len, "Before you loaded a save"); break;
	case HIST_SAVE: snprintf(out, len, "Postcard %d before you saved over it", SLOT_NO(slot)); break;
	case HIST_RESET: snprintf(out, len, "Before the game was reset"); break;
	case HIST_START: snprintf(out, len, "Your old spot when you chose Start game"); break;
	case HIST_DELETE: snprintf(out, len, "Postcard %d before you tossed it", SLOT_NO(slot)); break;
	case HIST_RESTORE: snprintf(out, len, "Before you went back to an older save"); break;
	default: snprintf(out, len, "-"); break;
	}
}

static const char *card_kind(hist_kind_t k)
{
	return k == HIST_CARD_SESSION ? "When you started" : k == HIST_CARD_DAY ? "First of the day" : "Kept for you";
}

// "12 min ago", "3 h ago", else the date
static void age_text(char *out, size_t len, u32 saved)
{
	time_t now = time(NULL);
	if (saved && (time_t)saved <= now && now - saved < 60)
		snprintf(out, len, "just now");
	else if (saved && (time_t)saved <= now && now - saved < 3600)
		snprintf(out, len, "%d min ago", (int)((now - saved) / 60));
	else if (saved && (time_t)saved <= now && now - saved < 12 * 3600)
		snprintf(out, len, "%d h ago", (int)((now - saved) / 3600));
	else {
		time_t tt = saved;
		struct tm *tm = gmtime(&tt);   // the 3DS clock is local time already
		if (!saved || !tm)
			snprintf(out, len, "-");
		else
			strftime(out, len, "%b %d  %H:%M", tm);
	}
}

static void card_select(browser_t *b)
{
	b->card_saves = -1;
	if (b->card_sel >= b->cards_n)
		return;
	FILE *f = fopen(b->cards[b->card_sel].e.path, "rb");
	u8 *buf = malloc(16 * 128);
	if (f && buf && fread(buf, 1, 16 * 128, f) == 16 * 128)
		b->card_saves = card_saves(buf, 16 * 128);
	if (f)
		fclose(f);
	free(buf);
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
static const char states_repaired_fail_osd[] BB_MENU_CONST = "That save was damaged: loaded its backup, could not fix the file";
static const char states_restarted_osd[] BB_MENU_CONST = "That save is damaged: the game was restarted";
static const char states_other_disc_osd[] BB_MENU_CONST = "That save is for a disc that is not part of this game here";
static const char states_nomem_osd[] BB_MENU_CONST = "Not enough memory to load a postcard";
static const char states_empty_osd[] BB_MENU_CONST = "Postcard %d is empty";
static const char states_gone_osd[] BB_MENU_CONST = "That postcard is gone";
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

BB_MENU_CODE bool states_load_expected(const char *path, int slot, const states_token_t *expected,
	bool (*take_undo)(void *), void *undo_ctx, bool *kept_out,
	bool (*unserialize)(const void *, size_t), const char **alert_out, const char **osd_out, bool *partly_out)
{
	safe_format_t fmt = emu_state_format();
	safe_info_t info;
	unsigned skip = 0;
	bool ok = false, found = false, version = false, changed = false, no_memory = false, other_disc = false;
	if (kept_out) *kept_out = false;
	*partly_out = false; *alert_out = *osd_out = NULL;
	for (;;) {
		void *buf = safe_load(path, &fmt, skip, &info);
		found |= info.rejected; no_memory |= info.failed;
		if (!buf) break;
		found = true; skip |= (2u << info.from) - 1;
		if (expected) {
			state_result_t chk = state_check(buf, fmt.size);
			if (chk != STATE_OK) { version |= chk == STATE_VERSION; free(buf); continue; }
			if (!states_token_matches_buf(buf, fmt.size, info.from, expected)) { free(buf); *osd_out = states_stale_load_osd; return false; }
			if (take_undo && kept_out) *kept_out = take_undo(undo_ctx);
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
		if (info.from != SAFE_CURRENT) {
			bool fixed = safe_repair(path, &fmt, buf, info.from);
			const char *dot = strrchr(path, '.');
			if (slot >= -1 && dot) {
				char prefix[PATH_LEN];
				snprintf(prefix, sizeof(prefix), "%.*s", (int)(dot - path), path);
				state_thumb_restore(prefix, slot);
			}
			*alert_out = fixed ? states_repaired_osd : states_repaired_fail_osd;
		}
		free(buf); break;
	}
	if (ok) return true;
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
		bool ok = f && !fstat(fileno(f), &st) && ps1_sealed_from_fp(f, (size_t)st.st_size, &fmt, true, &t) &&
			t.id == exp->id && t.crc == exp->crc && t.data_len == exp->data_len && t.saved == exp->saved;
		if (f && fclose(f)) ok = false;
		return ok;
	}
	if (exp->kind != STATES_TOKEN_RAW)
		return false;
	u32 rcrc = 0, rlen = 0;
	return ps1_raw_crc(source_path, &rcrc, &rlen) && rcrc == exp->crc && rlen == exp->data_len;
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
BB_MENU_CODE void states_slots_scan(const char *prefix, int *used, int *free_card)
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

int states_backup_slot(const char *path, const char *group, hist_entry_t *entry)
{
	safe_format_t fmt = postcard_format();
	postcard_change change = postcard_archive(path, &fmt, group, strrchr(path, '.'), HIST_SAVE, &postcard_meta, false);
	if (change.result == POSTCARD_MISSING) return 0;
	if (change.result != POSTCARD_KEPT) return -1;
	*entry = change.entry;
	return 1;
}

BB_MENU_CODE int states_backup_slot_expected(const char *path, const char *group, hist_entry_t *entry, const states_token_t *expected)
{
	if (!expected) return states_backup_slot(path, group, entry);
	safe_format_t fmt = postcard_format();
	postcard_change change = postcard_archive_expected(path, &fmt, group, strrchr(path, '.'), HIST_SAVE, &postcard_meta, false, expected);
	if (change.result == POSTCARD_MISSING) return 0;
	if (change.result == POSTCARD_STALE) return -2;
	if (change.result != POSTCARD_KEPT) return -1;
	*entry = change.entry;
	return 1;
}

int states_swap_slot(const char *path, const char *thumb, const char *group, const hist_entry_t *entry, hist_entry_t *moved)
{
	unsigned present;
	safe_name_t names = safe_candidates(path, &present);
	if (names == SAFE_NAME_UNREADABLE || (present && !(present & (1u << SAFE_CURRENT)))) return -1;
	if (present && !history_adopt(group, HIST_SAVE, strrchr(path, '.'), path, thumb, postcard_saved(path), moved)) return -1;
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
	postcard_change change = postcard_archive(path, &fmt, group, strrchr(path, '.'), HIST_DELETE, &postcard_meta, true);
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
	if (snprintf(prefix, sizeof(prefix), "%s/%s", PSX3D_STATE_DIR, group) < (int)sizeof(prefix) &&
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
	const char *game = strrchr(j->prefix, '/');
	game = game ? game + 1 : j->prefix;
	slot_path(path, sizeof(path), j->prefix, j->slot, false);
	snprintf(ext, sizeof(ext), ".st%d", j->slot);
	j->change = postcard_archive_expected(path, &j->format, game, ext, HIST_DELETE, &postcard_meta, true, &j->expected);
}

// ---------------------------------------------------------------- drawing

static void draw_tex(C3D_Tex *t, float x, float y, float w, float h, float z); /* rendered by the shared savestates component */

static void when_text(char *out, size_t len, u32 saved)
{
	time_t tt = saved;
	struct tm *tm = gmtime(&tt);   // the 3DS clock is local time already
	if (!saved || !tm)
		snprintf(out, len, "-");
	else
		strftime(out, len, "%b %d %Y  %H:%M", tm);
}

static void draw_preview(C3D_Tex *t, int sel, const char *empty, const char *line); /* rendered by the shared savestates component */

static void draw_top(void *ud); /* rendered by the shared savestates component */


#define STATES_BAR_MAX 5

// B Back; loading: R next page. Slots: X Delete (a used slot), A Save / Load
// (nothing to load: no A). Auto-saves: A Load. Cards: A Restore.
static int states_bar(const browser_t *b, ui_button_t *out)
{
	int n = 0;
	out[n++] = (ui_button_t){KEY_B, b->confirm ? "Cancel" : "Back", b->confirm ? UI_ICON_CROSS : UI_ICON_BACK, false};
	if (!b->saving && !b->confirm) {   // the pages around this one, by name
		static const char *const page[] = { "Slots", "Auto-saves", "Cards" };
		out[n++] = (ui_button_t){KEY_L, page[(b->page + 2) % 3], UI_ICON_LEFT, false};
		out[n++] = (ui_button_t){KEY_R, page[(b->page + 1) % 3], UI_ICON_RIGHT, false};
	}
	if (b->page == STATES_PAGE_RING) {
		if (b->ring_sel < b->ring_n)
			out[n++] = (ui_button_t){KEY_A, "Load", UI_ICON_LOAD, false};
	} else if (b->page == STATES_PAGE_CARDS) {
		if (b->cards_n)
			out[n++] = (ui_button_t){KEY_A, "Restore", UI_ICON_LOAD, false};
	} else {
		const slot_t *s = &b->slot[b->sel];
		if (s->used)
			out[n++] = (ui_button_t){KEY_X, "Delete", UI_ICON_TRASH, false};
		if (b->saving || s->used)
			out[n++] = (ui_button_t){KEY_A, b->saving ? "Save" : "Load", b->saving ? UI_ICON_SAVE : UI_ICON_LOAD, false};
	}
	return n;
}

// The Slots page is the shared postcard board (postcards.h); this browser
// owns the slot textures, the view only points at them.
static pc_view slot_view;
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
	bb_later_do(&del->task);
}
static void view_sync(browser_t *b)
{
 pc_view *v=&slot_view;
 for(int i=0;i<SLOTS;i++) {
  pc_card *c=&v->card[i];slot_t *s=&b->slot[i];
  if(i==slot_tossed)continue;   // keeps its picture until it has landed
  c->used=s->used;c->saved=s->saved;c->tex=s->tex_ok?&s->tex:NULL;c->tw=TW;c->th=TH;
 }
 v->now.tex=b->now_ok?&b->now:NULL;v->now.tw=TW;v->now.th=TH;
 v->sel=b->sel;v->confirm_replace=b->confirm && !b->confirm_delete;v->confirm_delete=b->confirm && b->confirm_delete;
 v->nbar=states_bar(b,v->bar);
}
static flist_t state_list;
static int backup_rows(const browser_t *b)
{ return b->page==STATES_PAGE_CARDS?b->cards_n:SLOTS; }

static int *backup_selection(browser_t *b)
{
 if(b->page==STATES_PAGE_CARDS)return &b->card_sel;
 return b->page==STATES_PAGE_RING?&b->ring_sel:&b->sel;
}

static const char *state_label(int row,void *ud) {
 browser_t *b=ud;static char line[96];
 if(b->page==STATES_PAGE_CARDS) {
  card_copy_t *c=&b->cards[row];snprintf(line,sizeof(line),"Card %s - %s",c->label+12,card_kind(c->e.kind));
 } else if(b->page==STATES_PAGE_RING){if(row<b->ring_n)snprintf(line,sizeof(line),"Auto-save %d · %s",row+1,ring_tag(b->ring_e[row].kind));else snprintf(line,sizeof(line),"Auto-save %d",row+1);}   /* "Empty" once, as the value */
 else snprintf(line,sizeof(line),"Slot %d",SLOT_NO(row));
 return line;
}
static bool ring_unavailable(const browser_t *b) { return b->ring_n < 0; }
static const char *state_value(int row,void *ud) {
 browser_t *b=ud;static char when[40];
 if(b->page==STATES_PAGE_CARDS){age_text(when,sizeof(when),(u32)b->cards[row].e.when);return when;}
 if(b->page==STATES_PAGE_RING && ring_unavailable(b))return "Unavailable";
 slot_t *slot=b->page==STATES_PAGE_RING?&b->ring[row]:&b->slot[row];
 if(!slot->used)return "Empty";
 if(slot->saved){age_text(when,sizeof(when),slot->saved);return when;}return "Saved";
}
static void draw_bottom(void *ud); /* rendered by the shared savestates component */

// ---------------------------------------------------------------- run

static void lift_update(browser_t *b, slot_t *slots, int sel)
{
 u64 now=svcGetSystemTick();
 float dt=b->motion_tick?(float)(now-b->motion_tick)/SYSCLOCK_ARM11:0;
 b->motion_tick=now;
 b->t+=dt;
 for(int i=0;i<SLOTS;i++)
  ui_motion_settle(&slots[i].lift,&slots[i].lift_v,i==sel?1.0f:0.0f,UI_MOTION_SETTLE_RATE,dt);
}

// grid navigation and touch; true: the selected cell was picked
static bool grid_input(u32 k, int *sel, bool slots)
{
 if(slots) {
  return (k&KEY_A)!=0;
 }
 k=ui_list_input(&state_list,SLOTS,sel,k,false);
 return (k&KEY_A)!=0;
}

// A here goes back into the game (a load, a save, an older moment): that one dims; the rest are menus.
static bool pick_plays(const browser_t *b)
{
	if (b->page == STATES_PAGE_RING) return b->ring_sel < b->ring_n;
	if (b->page != STATES_PAGE_SLOTS) return false;   // the memory cards ask first
	const slot_t *s = &b->slot[b->sel];
	return b->saving ? !s->used || (b->confirm && !b->confirm_delete) : s->used;
}
static void slot_confirm(browser_t *board, ui_guard_t *guard, bool deleting)
{
	ui_page_navigate(PAGE_POSTCARD_INLINE);
	board->confirm = true;
	board->confirm_delete = deleting;
	ui_guard_arm(guard, 0);
}
int states_run(bool saving, const char *prefix, const char *title, int *slot, states_pick_t *pick)
{
	static browser_t b;
 memset(&state_list,0,sizeof(state_list));
	memset(&b, 0, sizeof(b));
	b.saving = saving;
	b.title = title;
	b.page = saving ? STATES_PAGE_SLOTS : pick->page;
	b.sel = (*slot >= 0 && *slot < SLOTS) ? *slot : 0;
	const int open_sel = b.sel;
	bool settle = !saving;   // loading: one move to the newest once the dates are read, until the first press or touch
	unsigned linear_before = (unsigned)(linearSpaceFree() / 1024);
	bool ring_loaded = false, cards_loaded = false;
	ps1_delete_job del = { 0 };
	slot_job job = { .job = { .card = -1, .toss_state = &del.task.state }, .prefix = prefix };
	u32 listed = board_open(&b, prefix, &ring_loaded, &cards_loaded, job.listed_present), unread = (1u << SLOTS) - 1u;   // no slot read yet
	u32 shown[SLOTS] = { 0 };
	states_token_t tokens[SLOTS], confirm_tok = { 0 };
	memset(tokens, 0, sizeof(tokens));
	pc_fill_guard(&job.job);   // Home, sleep and exit wait for a read in flight
 pc_open(&slot_view,saving,false,title,"PS1");slot_tossed=-1;
 const bool paper=theme_is_room();
 u64 postcard_tick=svcGetSystemTick();
 {int used=0;for(int i=0;i<SLOTS;i++)used+=b.slot[i].used;
  log_printf("pause: PS1 %s board, %d of %d slots used, linear free %uK -> %uK (the slot pictures took %uK)\n",saving?"save":"load",used,SLOTS,
   linear_before,(unsigned)(linearSpaceFree()/1024),linear_before-(unsigned)(linearSpaceFree()/1024));}

	int result = -1;
	ui_guard_t guard = {0};   // Replace? and Toss?: the second press waits UI_GUARD_DESTRUCTIVE_TICKS from the question's first drawn frame
	bool deleting = false;
	while (aptMainLoop()) {
		if (dev_tick(true) || dev_ui_pending()) break;
		input_poll();
		ui_button_t bar[STATES_BAR_MAX];
		u32 edges = input_keys_down();
		u32 k = deleting ? 0 : ui_bar_input(bar, states_bar(&b, bar), edges);
		if (edges || (input_keys_held() & (KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT | KEY_CPAD_UP | KEY_CPAD_DOWN | KEY_CPAD_LEFT | KEY_CPAD_RIGHT)))
			settle = false;   // the player is choosing: the board never moves the selection after this
		int before_card = b.card_sel;
		if (deleting) {
			if (ps1_delete_step(&b, prefix, &del, &deleting, shown, tokens)) postcard_tick = svcGetSystemTick();
		} else if (b.page == STATES_PAGE_SLOTS) {
			int before = b.sel; slot_view.sel = b.sel;
			bool hit = !pc_animating(&slot_view) && pc_input(&slot_view, &k);
			b.sel = slot_view.sel;
			if (hit) k |= KEY_A;
			if (before != b.sel) { b.confirm = false; settle = false; }
		} else if (paper) k = ui_card_input_ends(&state_list, backup_rows(&b), backup_selection(&b), k);
		if (b.confirm) k = ui_guard_keys(k, ui_guard_age(&guard, ui_motion_clock()), UI_GUARD_DESTRUCTIVE_TICKS);   /* guard touch after it becomes KEY_A */
		bool checked = !deleting && slot_check(&b, prefix, &unread, &k, &job, shown, tokens, &confirm_tok);
		k = ui_swap_keys(k, pick_plays(&b)?KEY_A:UI_SWAP_MENU);
		if (!deleting && !checked) slot_check(&b, prefix, &unread, &k, &job, shown, tokens, &confirm_tok);

		if (!deleting && !saving && (k & (KEY_L | KEY_R))) {
			ui_page_navigate(k & KEY_R ? PAGE_POSTCARDS_NEXT : PAGE_POSTCARDS_PREV);
			b.page = (b.page + (k & KEY_R ? 1 : 2)) % 3;
			b.confirm = false;
			if (b.page == STATES_PAGE_RING) ring_load(&b, prefix, &ring_loaded);
			else if (b.page == STATES_PAGE_CARDS) cards_load(&b, &cards_loaded);
			if (paper) state_list.init = false;
			if (!ui_page_turns()) sfx_play(SFX_MOVE);
			k = 0;
		}
		if (k & KEY_B) { if (!b.confirm) break; b.confirm = false; k = 0; }
		if (deleting) {
		} else if (b.page == STATES_PAGE_RING) {
			bool picked = paper ? (k & KEY_A) != 0 : grid_input(k, &b.ring_sel, false);
			if (picked && b.ring_sel < b.ring_n) {
				pick->page = STATES_PAGE_RING; pick->entry = b.ring_e[b.ring_sel];
				result = STATES_PAGE_RING; sfx_now(SFX_LOAD); sfx_card_closes(); break;
			}
		} else if (b.page == STATES_PAGE_CARDS) {
			if (!paper) k = ui_list_input(&state_list, b.cards_n, &b.card_sel, k, false);
			if (b.card_sel < b.card_top) b.card_top = b.card_sel;
			if (b.card_sel >= b.card_top + CARD_ROWS) b.card_top = b.card_sel - CARD_ROWS + 1;
			if (b.card_sel != before_card) card_select(&b);
			if ((k & KEY_A) && b.card_sel < b.cards_n &&
			    ui_confirm_destructive_action("Put this memory card back?",
					"The game restarts with this card. The card as it is now and the game as it is now are kept in the backups.",
					"A  Put it back", true)) {
				pick->page = STATES_PAGE_CARDS; pick->entry = b.cards[b.card_sel].e;
				result = STATES_PAGE_CARDS; break;
			}
		} else {
			bool picked = grid_input(k, &b.sel, true);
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
			} else if (picked && s->used) {
				pick->token = tokens[b.sel];
				result = STATES_PAGE_SLOTS; sfx_now(SFX_LOAD); sfx_card_closes(); break;
			} else if (picked) sfx_cancel();
			if ((k & KEY_X) && s->used) {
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
		if (settle && !(unread & listed) && job.job.card < 0 && !deleting && !b.confirm && !pc_animating(&slot_view)) {
			settle = false; b.sel = slot_newest(&b, open_sel);
		}
		int list_sel = *backup_selection(&b), n = backup_rows(&b);
		if (!paper) flist_update(&state_list, list_sel, n, UI_LIST_ROWS);
		else if (b.page != STATES_PAGE_SLOTS) ui_card_update(&state_list, list_sel, n);
		lift_update(&b, b.page == STATES_PAGE_RING ? b.ring : b.slot, b.page == STATES_PAGE_RING ? b.ring_sel : b.sel);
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
		ui_page_present(b.page != STATES_PAGE_SLOTS, draw_top, draw_bottom, &b);   // the board covers the game
		if (!deleting) slot_fill_step(&b, &job, &unread, listed, pc_animating(&slot_view), shown, tokens);   // after the frame
	}
	if (deleting) {
		bb_save_settle();
		if (del.change.result == POSTCARD_KEPT) states_deleted = (states_deleted_t){ true, del.slot, del.change.entry };
	}
	slot_take(NULL, &job, true, shown, NULL);   // a read still going: done before the board goes
	pc_fill_unguard();
	*slot = b.sel;
 if(slot_tossed>=0){slot_t *gone=&b.slot[slot_tossed];if(gone->tex_ok && gspHasGpuRight()){video_gpu_idle();C3D_TexDelete(&gone->tex);}memset(gone,0,sizeof(*gone));slot_tossed=-1;}
 pc_close(&slot_view);
	release(&b);
	return result;
}

typedef struct { C3D_Tex tex; bool tex_ok, older, over_failed; u32 saved; float t; const char *title; } resume_t;
static void resume_top(void *ud); /* shared presentation */
static void resume_bottom(void *ud); /* shared presentation */

// B and app close keep the Continue point. Y opens Older when there are backups.
int states_resume_prompt(const char *prefix, const char *title, bool over_failed)
{
	static resume_t r;
	memset(&r, 0, sizeof(r));
	r.over_failed = over_failed;
	r.title = title;
	{
		const char *game = strrchr(prefix, '/');
		hist_entry_t e;
		r.older = history_list(game ? game + 1 : prefix, false, &e, 1) > 0;
	}
	if (!state_stat(prefix, STATE_AUTO, &r.saved))
		return RESUME_NONE;
	u16 *px = malloc(TW * TH * 2);
	thm_hdr_t h;
	if (px && thumb_read(prefix, STATE_AUTO, px, &h, false)) {
		r.tex_ok = make_tex(&r.tex, px);
		r.saved = h.saved;
	}
	free(px);
	if (!ui_page_turn_pending(PAGE_OLDER_BACK)) ui_page_navigate(PAGE_CONTINUE_OPEN);
	int resume = RESUME_BACK;   // closed while asking: nothing chosen
	while (aptMainLoop()) {
		dev_tick_keys();
		input_poll();
		u32 k = ui_bar_input(bb_continue_bar, BB_CONTINUE_BUTTONS(r.older), input_keys_down());
		k = ui_swap_keys(k, KEY_A);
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
	return resume;
}

// ---------------------------------------------------------------- main menu

// The main menu's Continue tile: is there an auto-save, when was it made and
// its picture (tex is made only when *tex_ok comes back true).
bool states_auto_available(const char *prefix,u32 *saved)
{
 char path[PATH_LEN],bak[PATH_LEN+8];struct stat st;
 slot_path(path,sizeof(path),prefix,STATE_AUTO,false);
 snprintf(bak,sizeof(bak),"%s.bak",path);
 if(saved)*saved=0;
 if(stat(path,&st) && stat(bak,&st))return false;
 return true;
}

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
 char path[PATH_LEN], bak[PATH_LEN + 8];struct stat st;
 *saved=0;*picture=false;
 if(cancel && cancel(arg))return false;
 slot_path(path,sizeof(path),prefix,STATE_AUTO,false);
 snprintf(bak,sizeof(bak),"%s.bak",path);
 if(stat(path,&st)) {
  if(cancel && cancel(arg))return false;
  if(stat(bak,&st))return false;
 }
 if(cancel && cancel(arg))return false;
 thm_hdr_t h;
 if(px && (cancel?thumb_read_cancel(prefix,px,&h,cancel,arg):thumb_read(prefix,STATE_AUTO,px,&h,false))) {*picture=true;*saved=h.saved;}
 return !(cancel && cancel(arg));
}
bool states_auto_texture(C3D_Tex *tex,const u16 *px) {return make_tex(tex,px);}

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
