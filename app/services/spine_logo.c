#include "covers_internal.h"
#include "spine_logo.h"
#include "cold_code.h"
#include <png.h>
#include <time.h>
#include <dirent.h>
#ifdef __3DS__
BB_MENU_OBJECT;
BB_MENU_TEXT_STRINGS;
#endif

/* Transparent logo plus an alpha-only keyline, packed as RGBA4 tiles on the lane.
 * The RGB stays straight-alpha for the shelf's normal blend. */
unsigned spine_logo_extent(unsigned n)
{
	unsigned size = 8;
	while (size < n) size *= 2;
	return size;
}

size_t spine_logo_bytes(unsigned w, unsigned h)
{
	if (!w || w > SPINE_LOGO_W || !h || h > SPINE_LOGO_H) return 0;
	return spine_logo_extent(w + 2) * spine_logo_extent(2 * (h + 2)) * sizeof(u16);
}

static unsigned alpha(const u32 *px, int w, int h, int x, int y)
{
	return x >= 0 && x < w && y >= 0 && y < h ? px[y * w + x] & 255 : 0;
}

static unsigned tiled(unsigned x, unsigned y, unsigned stride)
{
	return (y & ~7u) * stride + (x & ~7u) * 8 +
		(x & 1) + ((y & 1) << 1) + ((x & 2) << 1) + ((y & 2) << 2) +
		((x & 4) << 2) + ((y & 4) << 3);
}

static bool pack_logo(const u32 *px, int w, int h, spine_logo_pixels *out)
{
	size_t bytes = spine_logo_bytes(w, h);
	u16 *data = bytes ? calloc(1, bytes) : NULL;
	if (!data) return false;
	unsigned tw = spine_logo_extent(w + 2);
	static const signed char neighbours[4][2] = {{-1, 0}, {1, 0}, {0, -1}, {0, 1}};
	unsigned ink = 0, light = 0;
	/* As with covers, memory row 0 is the top (v = 1). The outline
	 * occupies the next h+2 rows after the main image and its rim. */
	for (int y = -1; y <= h; y++) for (int x = -1; x <= w; x++) {
		unsigned a = alpha(px, w, h, x, y), near = a;
		int nx = x, ny = y;
		for (int d = 0; d < 4; d++) {
			int sx = x + neighbours[d][0], sy = y + neighbours[d][1];
			unsigned n = alpha(px, w, h, sx, sy);
			if (n > near) { near = n; nx = sx; ny = sy; }
		}
		if (near) {
			// Keep ink RGB under transparent edge texels so linear filtering
			// blends into paper without a dark fringe.
			u32 p = a ? px[y * w + x] : px[ny * w + nx];
			unsigned l = (54 * (p >> 24) + 183 * ((p >> 16) & 255) + 19 * ((p >> 8) & 255)) >> 8;
			ink += a;
			light += l * a;
			data[tiled(x + 1, y + 1, tw)] =
				((p >> 16) & 0xf000) | ((p >> 12) & 0x0f00) | ((p >> 8) & 0x00f0) | ((a + 8) / 17);
		}
		data[tiled(x + 1, y + h + 3, tw)] = 0xfff0 | ((near - a + 8) / 17);
	}
	if (!ink) {
		free(data);
		return false;
	}
	*out = (spine_logo_pixels){ .data = (u8 *)data, .w = w, .h = h, .light = light / ink };
	return true;
}

/* One scanline at a time keeps the temporary canvas off the Old 3DS heap.
 * Adam7 interleaves source rows, so only that format needs all the output sums. */
typedef struct { unsigned r, g, b, alpha, count; } ink_sum;
typedef struct { int left, top, right, bottom; } ink_box;
typedef struct {
	FILE *file;
	png_structp png;
	png_infop info;
	u8 *row;
	ink_sum *sums;
	u32 *pixels;
	u16 *columns;
	ink_box crop, ink;
	int w, h, ow, oh;
	bool no_room;         // memory ran out (a later try may work); else a refusal is the picture's own
} logo_decoder;

static void fit_logo(int w, int h, int *ow, int *oh)
{
	if (w * SPINE_LOGO_H > h * SPINE_LOGO_W) {
		*ow = w < SPINE_LOGO_W ? w : SPINE_LOGO_W;
		*oh = (h * *ow + w / 2) / w;
	} else {
		*oh = h < SPINE_LOGO_H ? h : SPINE_LOGO_H;
		*ow = (w * *oh + h / 2) / h;
	}
	if (!*ow) *ow = 1;
	if (!*oh) *oh = 1;
}

static u32 resolve_ink(const ink_sum *s)
{
	unsigned a = s->alpha;
	if (!a) return 0;
	return ((s->r + a / 2) / a) << 24 | ((s->g + a / 2) / a) << 16 |
	       ((s->b + a / 2) / a) << 8 | (a + s->count / 2) / s->count;
}

static void add_row(logo_decoder *d, int y, int pass, bool adam, int cols, ink_sum *sums)
{
	for (int i = 0; i < cols; i++) {
		int x = adam ? (int)PNG_COL_FROM_PASS_COL(i, pass) : i;
		if (x < d->crop.left || x >= d->crop.right) continue;
		const u8 *p = d->row + 4 * i;
		unsigned a = p[3];
		ink_sum *s = &sums[d->columns[x]];
		s->r += p[0] * a;
		s->g += p[1] * a;
		s->b += p[2] * a;
		s->alpha += a;
		s->count++;
		if (a < 16) continue;
		if (x < d->ink.left) d->ink.left = x;
		if (x >= d->ink.right) d->ink.right = x + 1;
		if (y < d->ink.top) d->ink.top = y;
		if (y >= d->ink.bottom) d->ink.bottom = y + 1;
	}
}

static void reduce_rows(logo_decoder *d, bool adam)
{
	int source_h = d->crop.bottom - d->crop.top;
	for (int pass = 0; pass < (adam ? 7 : 1); pass++) {
		int cols = adam ? (int)PNG_PASS_COLS(d->w, pass) : d->w;
		int rows = adam ? (int)PNG_PASS_ROWS(d->h, pass) : d->h;
		if (!cols) continue;
		for (int i = 0; i < rows; i++) {
			png_read_row(d->png, d->row, NULL);
			int y = adam ? (int)PNG_ROW_FROM_PASS_ROW(i, pass) : i;
			if (y < d->crop.top || y >= d->crop.bottom) continue;
			int dest = (y - d->crop.top) * d->oh / source_h;
			ink_sum *sums = d->sums + (adam ? dest * d->ow : 0);
			add_row(d, y, pass, adam, cols, sums);
			if (!adam && (y + 1 - d->crop.top) * d->oh / source_h != dest) {
				for (int x = 0; x < d->ow; x++) d->pixels[dest * d->ow + x] = resolve_ink(&sums[x]);
				memset(sums, 0, d->ow * sizeof(*sums));
			}
		}
	}
	if (adam) for (int i = 0; i < d->ow * d->oh; i++) d->pixels[i] = resolve_ink(&d->sums[i]);
	png_read_end(d->png, NULL);
}

#ifndef LOGO_MALLOC
#define LOGO_MALLOC malloc   /* a host check refuses some (tests/app/covers) */
#endif
// libpng's and zlib's own memory: a refusal is a lack of memory (retried), not the picture's fault
static png_voidp logo_malloc(png_structp png, png_alloc_size_t n)
{
	png_voidp p = LOGO_MALLOC(n);
	if (!p) ((logo_decoder *)png_get_mem_ptr(png))->no_room = true;
	return p;
}

static bool decode_logo(logo_decoder *d)
{
	d->png = png_create_read_struct_2(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL, d, logo_malloc, NULL);
	if (d->png) d->info = png_create_info_struct(d->png);
	if (!d->info) return !(d->no_room = true);
	if (setjmp(png_jmpbuf(d->png))) return false;
	png_init_io(d->png, d->file);
	png_set_user_limits(d->png, 1024, 1024);
	png_set_chunk_malloc_max(d->png, 65536);
	png_set_chunk_cache_max(d->png, 8);
	static const png_byte ignored[] = "iCCP\0zTXt\0iTXt\0tEXt\0";
	png_set_keep_unknown_chunks(d->png, PNG_HANDLE_CHUNK_NEVER, ignored, 4);
	png_read_info(d->png, d->info);
	d->w = png_get_image_width(d->png, d->info);
	d->h = png_get_image_height(d->png, d->info);
	int depth = png_get_bit_depth(d->png, d->info), color = png_get_color_type(d->png, d->info);
	bool trns = png_get_valid(d->png, d->info, PNG_INFO_tRNS);
	if (depth == 16) png_set_strip_16(d->png);
	if (color == PNG_COLOR_TYPE_PALETTE) png_set_palette_to_rgb(d->png);
	if (color == PNG_COLOR_TYPE_GRAY && depth < 8) png_set_expand_gray_1_2_4_to_8(d->png);
	if (trns) png_set_tRNS_to_alpha(d->png);
	if (color == PNG_COLOR_TYPE_GRAY || color == PNG_COLOR_TYPE_GRAY_ALPHA) png_set_gray_to_rgb(d->png);
	if (!(color & PNG_COLOR_MASK_ALPHA) && !trns) png_set_add_alpha(d->png, 255, PNG_FILLER_AFTER);
	png_read_update_info(d->png, d->info);
	if (!d->crop.right) d->crop = (ink_box){0, 0, d->w, d->h};
	if (d->crop.right > d->w || d->crop.bottom > d->h ||
	    png_get_rowbytes(d->png, d->info) != (size_t)d->w * 4) return false;
	int cw = d->crop.right - d->crop.left, ch = d->crop.bottom - d->crop.top;
	fit_logo(cw, ch, &d->ow, &d->oh);
	bool adam = png_get_interlace_type(d->png, d->info) == PNG_INTERLACE_ADAM7;
	d->row = malloc(d->w * 4);
	d->columns = malloc(d->w * sizeof(*d->columns));
	d->pixels = malloc(d->ow * d->oh * sizeof(*d->pixels));
	d->sums = calloc(d->ow * (adam ? d->oh : 1), sizeof(*d->sums));
	if (!d->row || !d->columns || !d->pixels || !d->sums) return !(d->no_room = true);
	for (int x = d->crop.left; x < d->crop.right; x++) d->columns[x] = (x - d->crop.left) * d->ow / cw;
	d->ink = (ink_box){d->w, d->h, 0, 0};
	reduce_rows(d, adam);
	return d->ink.right > d->ink.left && d->ink.bottom > d->ink.top;
}

static void clear_decode(logo_decoder *d)
{
	if (d->png) png_destroy_read_struct(&d->png, &d->info, NULL);
	free(d->sums);
	free(d->columns);
	free(d->row);
	free(d->pixels);
	d->sums = NULL;
	d->columns = NULL;
	d->row = NULL;
	d->pixels = NULL;
}

bool spine_logo_decode(const char *file, spine_logo_pixels *out, bool *refused)
{
	logo_decoder d = { .file = safe_text_open(file, 4 * 1024 * 1024) };
	if (refused) *refused = false;
	if (!d.file) return false;
	bool ok = decode_logo(&d);
	if (ok && ((d.w - (d.ink.right - d.ink.left)) * d.ow >= d.w ||
	           (d.h - (d.ink.bottom - d.ink.top)) * d.oh >= d.h)) {
		d.crop = d.ink;
		clear_decode(&d);
		ok = !(d.no_room = fseek(d.file, 0, SEEK_SET)) && decode_logo(&d);   // (a failed seek: not the picture's fault)
	}
	if (ok) d.no_room = !(ok = pack_logo(d.pixels, d.ow, d.oh, out));
	if (refused) *refused = !ok && !d.no_room;
	clear_decode(&d);
	fclose(d.file);
	return ok;
}

enum spine_logo_answer spine_logo_search(char names[][256], int n, bool raw_first,
                                         spine_logo_ask ask, void *context, spine_logo_pixels *out)
{
	if (n <= 0) return SPINE_LOGO_STOP;
	bool all_missing = true;
	for (int pass = 0; pass < COVER_SOURCES; pass++) {
		int source = raw_first ? COVER_SOURCES - 1 - pass : pass;
		for (int i = 0; i < n; i++) {
			enum spine_logo_answer answer = ask(context, source, names[i], out);
			if (answer == SPINE_LOGO_FOUND || answer == SPINE_LOGO_STOP) return answer;
			if (answer != SPINE_LOGO_MISSING) all_missing = false;
		}
	}
	return all_missing ? SPINE_LOGO_MISSING : SPINE_LOGO_RETRY;
}

typedef struct {
	u32 magic, checksum;
	u16 w, h;
	u16 key_len, path_len, code_len;
	u8 light, publisher;
} spine_logo_header;
#define SPINE_MAGIC 0x33474c53u  /* SLG3: native shelf size */
#define SPINE_LEGACY_MAGIC 0x32474c53u
#define SPINE_MISS_TTL (7 * 24 * 60 * 60)

static u64 disk_hash(const cover_record *r);
// A release's spine logo identity (the cache file's name): its key, path and product code.
u64 spine_logo_identity(const char *key, const char *path, const char *code)
{
	cover_record r;
	snprintf(r.key, sizeof(r.key), "%s", key);
	snprintf(r.path, sizeof(r.path), "%s", path);
	snprintf(r.group, sizeof(r.group), "%s", code);
	return disk_hash(&r);
}

static u64 disk_hash(const cover_record *r)
{
	/* The pathname allows duplicate ROM basenames to choose different candidates.
	 * The reader also checks the complete identity, including the product code. */
	u64 hash = covers_name_hash(r->key);
	const char *parts[] = { r->path, r->group };
	for (unsigned i = 0; i < sizeof(parts) / sizeof(parts[0]); i++) {
		hash = (hash ^ 0xff) * 1099511628211ull;
		for (const char *p = parts[i]; *p; p++) hash = (hash ^ (u8)*p) * 1099511628211ull;
	}
	return hash;
}

static u32 pixel_checksum(const void *buf, size_t size)
{
	const u8 *bytes = buf;
	u32 hash = 2166136261u;
	for (size_t i = 0; i < size; i++) hash = (hash ^ bytes[i]) * 16777619u;
	return hash;
}

static bool read_exact(FILE *f, const char *text)
{
	char value[PATH_LEN];
	size_t size = strlen(text);
	return fread(value, 1, size, f) == size && !memcmp(value, text, size);
}

static bool read_identity(FILE *f, const cover_record *r)
{
	return read_exact(f, r->key) && fgetc(f) == '\n' &&
	       read_exact(f, r->path) && fgetc(f) == '\n' &&
	       read_exact(f, r->group) && fgetc(f) == '\n';
}

static bool read_logo(const char *path, const cover_record *r, bool legacy, spine_logo_pixels *out)
{
	FILE *f = safe_text_open(path, SPINE_LOGO_MAX_BYTES + 3 * PATH_LEN + sizeof(spine_logo_header));
	if (!f) return false;
	spine_logo_header h;
	size_t bytes = 0;
	if (fread(&h, sizeof(h), 1, f) == 1 && h.magic == (legacy ? SPINE_LEGACY_MAGIC : SPINE_MAGIC) &&
	    (!legacy || (h.w <= 148 && h.h <= 30)) &&
	    h.key_len == strlen(r->key) && h.path_len == strlen(r->path) && h.code_len == strlen(r->group) &&
	    read_identity(f, r))
		bytes = spine_logo_bytes(h.w, h.h);
	u8 *data = bytes ? malloc(bytes) : NULL;
	bool ok = data && fread(data, 1, bytes, f) == bytes && fgetc(f) == EOF && !ferror(f) &&
	          pixel_checksum(data, bytes) == h.checksum;
	fclose(f);
	if (ok) *out = (spine_logo_pixels){ .data = data, .w = h.w, .h = h.h, .light = h.light, .publisher = h.publisher };
	else free(data);
	return ok;
}

/* The spine logos on the card: 32-bit name hashes of the covers/<system>/<hash>.slg3 and .slg2 files, sorted. Listed once a boot by
 * the main lane (counted as a busy lane, so a launch's drain waits for it) and kept up to date as logos are written or
 * found missing, so a covered return knows which spines get a logo from the card before any was drawn. A fixed array
 * in the covers' core record (8 KB), allocated once at start-up before any big temporary block: it lives through games without a heap or linear block that could split
 * their largest free block, and needs no freeing. More logos than it holds: the list is incomplete and a return waits
 * (bounded by its cap) rather than call a logo missing. Guarded by the covers' list lock. */
#define cards_v (covers_core->spine_cards)
#define cards (covers_core->spine_card_state)

static int cmp_hash(const void *a, const void *b)
{
	u32 x = *(const u32 *)a, y = *(const u32 *)b;
	return x < y ? -1 : x > y;
}

bool spine_cards_listed(void) { return __atomic_load_n(&cards.listed, __ATOMIC_ACQUIRE); }

// Main lane, counted busy by its caller; a pause stops it at the next entry and it is done again later.
void spine_cards_scan(void)
{
	u32 *found = malloc(SPINE_CARDS_MAX * sizeof(*found));   // a short temporary: published below, then freed
	if (!found) {   // no room for the list: done, but incomplete (a return waits for unknown logos, bounded by its cap)
		covers_lock();
		cards.full = true;
		__atomic_store_n(&cards.listed, true, __ATOMIC_RELEASE);
		LightLock_Unlock(&covers_list_lock);
		return;
	}
	int n = 0;
	bool full = false;
	for (unsigned s = 0; s < bb_system_count; s++) {
		if (!bb_systems[s]->spine_art) continue;
		char dir[PATH_LEN];
		snprintf(dir, sizeof(dir), BBP_SHELF_SYSTEM_FMT, bb_systems[s]->id);
		DIR *d = opendir(dir);
		struct dirent *e;
		while (d && (e = readdir(d))) {
			if (covers_paused || covers_quit) { closedir(d); free(found); return; }
			unsigned long long h;
			char ext[8];
			if (sscanf(e->d_name, "%16llx.%7s", &h, ext) != 2 || (strcmp(ext, "slg3") && strcmp(ext, "slg2"))) continue;
			if (n == SPINE_CARDS_MAX) { full = true; break; }
			found[n++] = (u32)h;
		}
		if (d) closedir(d);
	}
	if (covers_paused || covers_quit) { free(found); return; }
	qsort(found, n, sizeof(*found), cmp_hash);
	covers_lock();
	memcpy(cards_v, found, n * sizeof(*found));
	cards.n = n;
	cards.full = full;
	__atomic_store_n(&cards.listed, true, __ATOMIC_RELEASE);
	LightLock_Unlock(&covers_list_lock);
	free(found);
}

// List lock held.
static int cards_find(u32 h)
{
	const u32 *at = bsearch(&h, cards_v, cards.n, sizeof(h), cmp_hash);
	return at ? (int)(at - cards_v) : -1;
}
static void cards_add(u64 hash)
{
	u32 h = (u32)hash;
	if (cards_find(h) >= 0) return;
	if (cards.n == SPINE_CARDS_MAX) { cards.full = true; return; }
	int at = cards.n;
	while (at > 0 && cards_v[at - 1] > h) { cards_v[at] = cards_v[at - 1]; at--; }
	cards_v[at] = h;
	cards.n++;
}
static void cards_remove(u64 hash)
{
	int at = cards_find((u32)hash);
	if (at < 0) return;
	memmove(cards_v + at, cards_v + at + 1, (cards.n - at - 1) * sizeof(*cards_v));
	cards.n--;
}

// A rescan (Hold Y): the kept shelf, the read-backs and the card listing are made again. List lock held, lanes stopped.
void covers_spine_forget(void)
{
	covers_spine_kept_free();
	covers_core->pack_tried = ~0u;   // no file read back until the next game (the files go too: covers_spine_files_forget)
	covers_core->pack_want = NULL;
	cards.n = 0;
	cards.full = false;
	__atomic_store_n(&cards.listed, false, __ATOMIC_RELEASE);
}

bool spine_logo_known_absent(u64 identity)
{
	return cards.listed && !cards.full && cards_find((u32)identity) < 0;
}

// List lock held: 1 this release's logo file is on the card, 0 it is not, -1 not known yet (not listed, or the list is
// incomplete): a return waits for an unknown one, bounded by its cap.
int spine_logo_on_card(const cover_record *r)
{
	if (!cards.listed) return -1;
	if (cards_find((u32)disk_hash(r)) >= 0) return 1;
	return cards.full ? -1 : 0;
}

static bool write_logo(const char *path, const cover_record *r, const spine_logo_pixels *p)
{
	size_t bytes = spine_logo_bytes(p->w, p->h);
	spine_logo_header h = { SPINE_MAGIC, pixel_checksum(p->data, bytes), p->w, p->h,
	                        strlen(r->key), strlen(r->path), strlen(r->group), p->light, p->publisher };
	FILE *f = safe_begin(path);
	return f && safe_finish(f, path, fwrite(&h, sizeof(h), 1, f) == 1 &&
	                        fprintf(f, "%s\n%s\n%s\n", r->key, r->path, r->group) > 0 &&
	                        fwrite(p->data, 1, bytes, f) == bytes);
}

static bool known_missing(const char *path, const cover_record *r, time_t now)
{
	FILE *f = safe_text_open(path, 3 * PATH_LEN + 64);
	if (!f) return false;
	char stamp[48], *end;
	bool ok = fgets(stamp, sizeof(stamp), f) && !strncmp(stamp, "SLG2 ", 5);
	if (ok) {
		errno = 0;
		long long until = strtoll(stamp + 5, &end, 10);
		ok = !errno && end > stamp + 5 && !strcmp(end, "\n") &&
		     until > now && until - now <= SPINE_MISS_TTL &&
		     read_identity(f, r) && fgetc(f) == EOF && !ferror(f);
	}
	fclose(f);
	return ok;
}

static void remember_missing(const char *path, const cover_record *r, time_t now)
{
	FILE *f = safe_begin(path);
	if (f) safe_finish(f, path, fprintf(f, "SLG2 %lld\n%s\n%s\n%s\n",
	                   (long long)now + SPINE_MISS_TTL, r->key, r->path, r->group) > 0);
}

static __attribute__((noipa,section(".bb_menu.text.setup_spine_download")))
bool spine_download_checked(cover_lane *lane,const cover_record *r,const char *miss_path,
                            time_t now,bool cache_only,bool *retry,spine_logo_pixels *logo)
{
	if (sw_nonet) return false;
	if (now > 0 && known_missing(miss_path, r, now)) { lane->confirmed_miss = true; return false; }
	if (cache_only) {
		*retry = true;
		return false;
	}
	enum spine_logo_answer answer = covers_spine_download(lane, r, logo);
	if (answer != SPINE_LOGO_FOUND) {
		lane->confirmed_miss = answer == SPINE_LOGO_MISSING;
		*retry = answer == SPINE_LOGO_RETRY || (answer == SPINE_LOGO_STOP && covers_paused);
		if (answer == SPINE_LOGO_MISSING && now > 0 && !covers_paused && !covers_quit) {
			covers_folder_for(miss_path);
			remember_missing(miss_path, r, now);
		}
		return false;
	}
	return true;
}

// Store scans horizontally in the existing bounded logo pool. The shelf
// rotates every texture clockwise, so undo that turn for an upright source.
static bool spine_from_picture(const char *file, cover_t *out)
{
	int w, h;
	u32 *px = box_scan(file, SPINE_LOGO_W, &w, &h, NULL);
	if (!px) return false;
	bool upright = h > w;
	int length = upright ? h : w, across = upright ? w : h;
	int height = across > SPINE_LOGO_H ? SPINE_LOGO_H : across;
	int width = (length * height + across / 2) / across;
	u32 *turned = malloc(width * height * sizeof(*turned));
	spine_logo_pixels logo = {0};
	if (turned) {
		for (int y = 0; y < height; y++) for (int x = 0; x < width; x++) {
			int u = x * length / width, v = y * across / height;
			turned[y * width + x] = px[upright ? u * w + w - 1 - v : v * w + u];
		}
		bool ok = pack_logo(turned, width, height, &logo);
		free(turned);
		if (ok) *out = (cover_t){ .data = logo.data, .w = width, .h = height, .publisher = BOX_SCAN_ART };
	}
	free(px);
	return logo.data != NULL;
}

bool covers_spine_load(cover_lane *lane, const cover_record *r, bool cache_only, bool *retry, cover_t *out)
{
	spine_logo_pixels logo = {0};
	const bb_spine_art *spine = r->system ? r->system->spine_art : NULL;
	*retry = false;
	char scan[PATH_LEN];
	if (box_face_find(r->path, BOX_SPINE, scan, sizeof(scan)) && spine_from_picture(scan, out)) return true;
	if (!spine || (spine->eligible && !spine->eligible(r->path))) return false;
	const char *system = r->system->id;
	char path[PATH_LEN], other[PATH_LEN];
	u64 hash = disk_hash(r);
	snprintf(path, sizeof(path), BBP_SPINE_LOGO_FMT, system, (unsigned long long)hash, ".slg3");
	bool legacy = false;
	// The finished listing says this release has no logo file: no card read (one took 350 ms on the White after a
	// game, queued in front of the logos a return waits for).
	covers_lock();
	bool on_card = spine_logo_on_card(r) != 0;
	LightLock_Unlock(&covers_list_lock);
	if (!on_card && cache_only && !sw_nonet) {   // nothing on the card: straight to the network queue
		*retry = true;
		return false;
	}
	if (!on_card || !read_logo(path, r, false, &logo)) {
		covers_lock();
		cards_remove(hash);   // not (or no longer) on the card: a return does not wait for it
		LightLock_Unlock(&covers_list_lock);
		if (on_card && (cache_only || sw_nonet)) {
			snprintf(other, sizeof(other), BBP_SPINE_LOGO_FMT, system, (unsigned long long)hash, ".slg2");
			legacy = read_logo(other, r, true, &logo);
			if (legacy) { covers_lock(); cards_add(hash); LightLock_Unlock(&covers_list_lock); }
		}
		if (!legacy) {
			time_t now = time(NULL);
			snprintf(other, sizeof(other), BBP_SPINE_LOGO_FMT, system, (unsigned long long)hash, ".slg2-none");
			if (!spine_download_checked(lane,r,other,now,cache_only,retry,&logo)) return false;
			if (covers_paused || covers_quit) {
				free(logo.data);
				*retry = covers_paused;
				return false;
			}
			if (spine->publisher_id) logo.publisher = spine->publisher_id(r->path);
			covers_folder_for(path);
			if (write_logo(path, r, &logo)) {   // listed only once it is really on the card
				covers_lock();
				cards_add(hash);
				LightLock_Unlock(&covers_list_lock);
			}
		}
	}
	*out = (cover_t){ .data = logo.data, .w = logo.w, .h = logo.h, .lowres = legacy,
	                  .brightness = logo.light, .publisher = logo.publisher };
	return true;
}
