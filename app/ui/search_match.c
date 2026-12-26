// Search only the published system shelves. Each hit lives until the next shelf build.
#include "collection_search.h"
#include "cold_code.h"
#include <stdlib.h>
#include <string.h>

BB_MENU_OBJECT;

static unsigned lower(unsigned c)
{
 if (c >= 'A' && c <= 'Z') return c + 32;
 if (c < 128) return c;
 if (c >= 0x300 && c <= 0x36f) return 0;
 if (c >= 0xc0 && c <= 0x17f) {
  static const char latin[] =
   "aaaaaa ceeeeiiiidnooooo ouuuuy  aaaaaa ceeeeiiiidnooooo ouuuuy y"
   "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiii  jjkk llllll "
   " llnnnnnn nnoooooo  rrrrrrsssssssstttt  uuuuuuuuuuuuwwyyyzzzzzzs";
  if (latin[c - 0xc0] != ' ') return latin[c - 0xc0];
  if (c == 0xc6 || c == 0xde) return c + 32;
  if (c == 0x152) return c + 1;
 }
 if ((c >= 0x391 && c <= 0x3ab) || (c >= 0x410 && c <= 0x42f)) return c + 32;
 if (c >= 0x400 && c <= 0x40f) return c + 80;
 return c;
}

// Keep UTF-8 intact outside the folding table. Invalid bytes never consume the following character.
static void fold(char *out, const char *src)
{
 const unsigned char *p = (const unsigned char *)src;
 while (*p) {
  const unsigned char *start = p;
  unsigned c = *p++;
  if (c >= 0xc2 && c < 0xe0 && (*p & 0xc0) == 0x80) {
   c = ((c & 31) << 6) | (*p++ & 63);
  } else if (c >= 128) { *out++ = (char)*start; continue; }
  c = lower(c);
  if (c >= 128) { *out++ = 0xc0 | (c >> 6); *out++ = 0x80 | (c & 63); }
  else if (c) *out++ = (char)c;
 }
 *out = 0;
}

static bool contains(const char *text, const char *word, size_t len)
{
 for (; *text; text++)
  if (*text == *word && !strncmp(text, word, len)) return true;
 return false;
}

static bool matches(const char *query, const char *title, const char *file)
{
 while (*query) {
  if (*query == ' ') { query++; continue; }
  size_t len = strcspn(query, " ");
  if (!contains(title, query, len) && !contains(file, query, len)) return false;
  query += len;
 }
 return true;
}

static int search_compare(const void *a, const void *b)
{
 const search_hit *x = a, *y = b;
 if (x->prefix != y->prefix) return y->prefix - x->prefix;
 int order = strcmp(x->title, y->title);
 if (order) return order;
 return x->row != y->row ? x->row - y->row : x->at - y->at;
}

bool search_collect(collection_search *s, const shelf_view *v, const char *query, bool refresh)
{
 char needle[SEARCH_QUERY];
 fold(needle, query);
 size_t length = strlen(needle);
 search_hit *hits = v->total ? malloc(sizeof(*hits) * v->total) : NULL;
 if (v->total && !hits) return false;
 int n = 0;
 for (int r = 0; r < v->nrows; r++) {
  const shelf_row *row = &v->rows[r];
  if (!row->system) continue;
  for (int i = 0; i < row->n && n < v->total; i++) {
   const shelf_box *b = &row->box[i];
   bb_catalog_item item;
   if (!bb_library_item(b->system, b->row, &item)) continue;
   bb_library_key(b->system, &item);
   if (strcmp(item.key, b->key)) continue;
   char file[sizeof(item.path)];
   char *base = strrchr(item.path, '/');
   char *name = base ? base + 1 : item.path;
   char *ext = strrchr(name, '.');
   if (ext && ext != name) *ext = 0;
   fold(file, name);
   search_hit *h = &hits[n];
   fold(h->title, b->title);
   if (!matches(needle, h->title, file)) continue;
   h->prefix = !strncmp(h->title, needle, length);
   h->row = r;
   h->at = i;
   n++;
  }
 }
 if (n > 1) qsort(hits, n, sizeof(*hits), search_compare);
 free(s->hit);
 s->hit = hits;
 s->count = n;
 s->focus = n && (!refresh || s->focus) ? 1 : 0;
 if (refresh && s->key[0]) {
  for (int i = 0; i < n; i++)
   if (!strcmp(v->rows[hits[i].row].box[hits[i].at].key, s->key)) { s->focus = i + 1; break; }
 }
 if (!refresh) strcpy(s->query, query);
 s->results = true;
 return true;
}

// Preview the actual shelf box, so the cover queue and card never see a synthetic catalog row.
void search_focus(collection_search *s, shelf_view *v, int focus)
{
 s->focus = focus < 0 ? 0 : focus > s->count ? s->count : focus;
 s->key[0] = 0;
 v->arm = false;
 v->side = v->turn_steps = v->turn_queued = v->turn_from = v->rev = 0;
 v->turn_home = false;
 v->cv = 0;
 v->pt0 = v->zt0 = v->t - 2;
 v->pdur = 1;
 v->play_t0 = -10;
 v->level = s->focus ? SHELF_ONE : SHELF_ALL;
 v->zoom = v->zfrom = v->zto = v->pull = v->pfrom = v->pto = s->focus ? 1 : 0;
 if (!s->focus) return;
 const search_hit *h = &s->hit[s->focus - 1];
 v->row = v->prow = h->row;
 v->cur = v->pidx = v->sel[h->row] = h->at;
 strcpy(s->key, v->rows[h->row].box[h->at].key);
}
