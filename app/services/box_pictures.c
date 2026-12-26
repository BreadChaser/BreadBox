/* Options runs these jobs on the menu file worker, with a snapshot of the game. */
#include "covers_internal.h"
#include "box_picker.h"
#include "spine_logo.h"
#include "cold_code.h"
BB_MENU_OBJECT_TEXT_CONST;

static void online_choices(box_choices *c, const cover_record *record)
{
 const bb_system_t *sys = record->system;
 if (!sys || !sys->cover_db) return;
 const char *db = sys->cover_db;
 const char *split = strchr(db, '|');
 if (split && strstr(record->key, "/1/")) db = split + 1;
 snprintf(c->database, sizeof(c->database), "%.*s", (int)strcspn(db, "|"), db);
 if (sys->cover_candidates)
  c->count = sys->cover_candidates(record->path, record->group, c->matches, BOX_MATCHES);
 else if (!strchr(record->key, '/')) {
  char serial[10] = "";
  boxart_disc_serial(record->path, serial);
  c->count = boxart_candidates(BOXART_DIR "/names.txt", BOXART_DIR "/serials.idx",
                               record->key, serial, c->matches, BOX_MATCHES);
 } else {
  snprintf(c->matches[0], sizeof(c->matches[0]), "%.255s", strrchr(record->key, '/') + 1);
  c->count = 1;
 }
 for (int i = 0; i < c->count; i++) {
  char identity[PATH_LEN + 448];
  snprintf(identity, sizeof(identity), "%s/%s/%s", record->path, c->database, c->matches[i]);
  snprintf(c->online[i], PATH_LEN, BBP_BOX_ONLINE_FMT, (unsigned long long)covers_name_hash(identity));
 }
}

void box_read_choices(void *arg)
{
 box_choices *c = arg;
 cover_record r;
 c->ok = false;
 if (!covers_core) return;
 covers_lock();
 bool found = cover_game(c->target.cover, &r) != NULL;
 LightLock_Unlock(&covers_list_lock);
 if (!found || !*r.path || (*c->game && strcmp(c->game, r.path))) return;
 strcpy(c->game, r.path);
 strcpy(c->key, r.key);
 c->count = 0;
 online_choices(c, &r);
 for (int face = BOX_FRONT; face <= BOX_BACK; face++) {
  box_files *list = &c->faces[face];
  list->count = list->current = 0;
  box_local_files(c->game, face, list);
  char path[PATH_LEN];
  if (!box_face_choice(c->game, face, path, sizeof(path))) continue;
  int offset = face == BOX_FRONT ? c->count : 0;
  for (int i = 0; i < offset; i++)
   if (!strcmp(path, c->online[i])) list->current = i + 1;
  if (list->current) continue;
  int i = 0;
  while (i < list->count && strcmp(list->files[i], path)) i++;
  if (i == list->count && i < BOX_FILES) strcpy(list->files[list->count++], path);
  if (i < list->count) list->current = offset + 1 + i;
 }
 c->ok = true;
}

static bool fetch_match(box_choices *c)
{
 char db[480], name[256], escaped[768], url[1400];
 covers_url_escape(c->database, db, sizeof(db));
 covers_thumb_name(c->matches[c->index ? c->index - 1 : 0], name, sizeof(name));
 covers_url_escape(name, escaped, sizeof(escaped));
 snprintf(url, sizeof(url), BB_THUMB_ROOT "%s/Named_Boxarts/%s.png", db, escaped);
 size_t bytes = 0;
 uint8_t *data = box_fetch_picture(url, &bytes, &c->stop);
 if (!data) return false;
 free(c->download);
 c->download = data;
 c->bytes = bytes;
 c->downloaded = c->index;
 return true;
}

// The hands map the whole square to a physical face. Fit in those coordinates
// first, then sample the small, already downscaled image into a tiled texture.
static void fit_preview(box_choices *c, const u32 *src, int w, int h)
{
 bool spine = c->face == BOX_SPINE;
 bool turn = spine && w > h;
 int sw = turn ? h : w, sh = turn ? w : h;
 float width = spine ? c->target.thickness : c->target.width;
 float height = c->target.height;
 if (width <= 0 || height <= 0) return;
 int tw = spine ? 32 : COVER_TEX;
 float scale = width / sw < height / sh ? width / sw : height / sh;
 int dw = (int)(tw * sw * scale / width + .5f), dh = (int)(COVER_TEX * sh * scale / height + .5f);
 if (dw < 1) dw = 1;
 if (dh < 1) dh = 1;
 if (dw > tw || dh > COVER_TEX) return;
 u16 *out = malloc(tw * COVER_TEX * sizeof(*out));
 if (!out) return;
 for (int y = 0; y < COVER_TEX; y++) for (int x = 0; x < tw; x++) {
  int dx = x - (tw - dw) / 2, dy = y - (COVER_TEX - dh) / 2;
  u32 p = 0x16171bff;
  if (dx >= 0 && dx < dw && dy >= 0 && dy < dh) {
   int u = dx * sw / dw, v = dy * sh / dh;
   p = src[turn ? (h - 1 - u) * w + v : v * w + u];
  }
  unsigned at = (y & ~7) * tw + (x & ~7) * 8 + (x & 1) + ((y & 1) << 1) +
                ((x & 2) << 1) + ((y & 2) << 2) + ((x & 4) << 2) + ((y & 4) << 3);
  out[at] = ((p >> 16) & 0xf800) | ((p >> 13) & 0x7e0) | ((p >> 11) & 31);
 }
 c->packed = (uint8_t *)out;
}

void box_read_preview(void *arg)
{
 box_choices *c = arg;
 c->ok = false;
 if (__atomic_load_n(&c->stop, __ATOMIC_ACQUIRE)) return;
 int w, h;
 if (!c->index && c->face != BOX_FRONT) {
  if (!c->faces[c->face].count) return;
  strcpy(c->selected, c->faces[c->face].files[0]);
 } else if (!c->index && !box_auto_front(c->key, c->game, c->selected, sizeof(c->selected))) {
  if (!c->count) return;
  strcpy(c->selected, c->online[0]);
 }
 int limit = c->face == BOX_SPINE ? SPINE_LOGO_W : c->face == BOX_BACK && !g_new3ds ? COVER_TEX / 2 : COVER_TEX;
 u32 *px = box_scan(c->selected, limit, &w, &h, &c->stop);
 if (!px && !__atomic_load_n(&c->stop, __ATOMIC_ACQUIRE) && c->face == BOX_FRONT && c->index >= 0 && c->index <= c->count && c->count &&
     !strcmp(c->selected, c->online[c->index ? c->index - 1 : 0]) && fetch_match(c))
  px = covers_memory_scan(c->download, c->bytes, COVER_TEX, &w, &h, &c->stop);
 if (!px) return;
 fit_preview(c, px, w, h);
 free(px);
 c->ok = c->packed != NULL;
}

void box_store_choice(void *arg)
{
 box_choices *c = arg;
 c->ok = false;
 int old = c->faces[BOX_FRONT].current;
 if (c->face == BOX_FRONT && c->download && c->index > 0 && c->index == c->downloaded &&
     c->index <= c->count && !strcmp(c->selected, c->online[c->index - 1])) {
  FILE *f = safe_begin(c->selected);
  if (!f || !safe_finish(f, c->selected, fwrite(c->download, 1, c->bytes, f) == c->bytes)) return;
 }
 c->ok = box_face_save(c->game, c->face, c->selected);
 if (c->ok && c->face != BOX_BACK) {
  covers_lock();
  covers_spine_kept_free();
  LightLock_Unlock(&covers_list_lock);
  covers_spine_files_forget();
 }
 if (c->ok && c->face == BOX_FRONT) {
  if (old > 0 && old <= c->count && strcmp(c->selected, c->online[old - 1]))
   remove(c->online[old - 1]);
  LightLock_Lock(&covers_state_lock);
  boxart_user_clear(c->key);
  LightLock_Unlock(&covers_state_lock);
  char path[PATH_LEN];
  covers_cache_path(c->key, ".cv2", path, sizeof(path));
  if (*path) remove(path);
 }
}
