#include "ui_format.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "library_model.h"
#include "bb_registry.h"
#include "bb_index.h"
#include "playlog.h"
#include "cold_code.h"

PSX3D_COLD bool bb_library_item(const bb_system_t *s, int row, bb_catalog_item *item)
{
	memset(item, 0, sizeof(*item));
	const bb_shell_ops *ops = s->shell;
	if (ops && ops->catalog) return ops->catalog(row, item);
	bb_entry e;
	if (!bb_index_get(s, row, item->path, sizeof(item->path), &e)) return false;
	ui_copy_text(item->title, sizeof(item->title), e.title);
	snprintf(item->key, sizeof(item->key), "%s", e.key);
	item->cover_id = bb_system_cover_id(s, row);
	return true;
}
// Favorites and the play log use "<system>:<key>" (breadbox_favorites.c).
PSX3D_COLD void bb_library_key(const bb_system_t *s, bb_catalog_item *item)
{
	if (strchr(item->key, ':')) return;
	char key[sizeof(item->key)];
	snprintf(key, sizeof(key), "%s:%.240s", s->id, item->key);
	snprintf(item->key, sizeof(item->key), "%s", key);
}

// Resolve actions against the current catalog, never an index saved before a publication.
// This runs only on an explicit action, with no filesystem work.
PSX3D_COLD int bb_library_resolve(const bb_library_game *b, bb_catalog_item *item)
{
 int count=bb_system_library_count(b->system);
 for(int row=0;row<count;row++) {
  if(!bb_library_item(b->system,row,item))continue;
  bb_library_key(b->system,item);
  if(!strcmp(item->key,b->key))return row;
 }
 return -1; // removed or not published yet: never launch a different game
}

PSX3D_COLD void bb_library_fill(bb_library_game *b, const bb_system_t *s, int row, const bb_catalog_item *item)
{
 *b=(bb_library_game){.system=s,.row=row,.cover=item->cover_id,.spine=-1,
  .fav=playlog_favourite(item->key),.last=playlog_last(item->key),.seconds=playlog_seconds(item->key),
  .discs=item->discs>0 ? (unsigned char)(item->discs<255 ? item->discs : 255) : 1};
 ui_copy_text(b->key,sizeof(b->key),item->key);
 ui_copy_text(b->title,sizeof(b->title),item->title);
}
static int sort_mode;
static PSX3D_COLD int compare(const void *a, const void *b)
{
 const bb_library_game *x=a,*y=b;
 if(sort_mode==BB_LIBRARY_SORT_RECENT && x->last!=y->last)return x->last>y->last ? -1 : 1;
 if(sort_mode==BB_LIBRARY_SORT_MOST && x->seconds!=y->seconds)return x->seconds>y->seconds ? -1 : 1;
 return strcasecmp(x->title,y->title);
}
PSX3D_COLD void bb_library_sort(bb_library_row *row, int mode)
{
 sort_mode=mode;
 for(int i=1;i<row->n;i++)if(compare(row->box+i-1,row->box+i)>0) {
  qsort(row->box,row->n,sizeof(*row->box),compare);
  break;
 }
}
// Back up n so it never splits a UTF-8 multibyte codepoint (continuation bytes are 10xxxxxx).
static PSX3D_COLD size_t utf8_floor(const char *s, size_t n)
{
	while (n && ((unsigned char)s[n] & 0xc0) == 0x80) n--;
	return n;
}

static PSX3D_COLD void item_stem(const bb_system_t *s, const bb_catalog_item *item, char *out, size_t cap)
{
	const char *src = item->path[0] ? item->path : item->title;
	const char *base = strrchr(src, '/');
	base = base ? base + 1 : src;
	ui_copy_text(out, cap, base);
	char *dot = strrchr(out, '.');
	if (!dot) return;
	if (s && s->extensions) {
		for (int i = 0; s->extensions[i]; i++)
			if (!strcasecmp(dot, s->extensions[i])) { *dot = 0; return; }
	}
	if (strlen(dot) <= 5 && !strchr(dot, ' ')) *dot = 0;
}

// Copy consecutive trailing (...) and [...] groups from stem, left-to-right.
static PSX3D_COLD void trailing_tags(const char *stem, char *out, size_t cap)
{
	size_t end = strlen(stem);
	while (end && stem[end - 1] == ' ') end--;
	size_t start = end;
	while (start > 0) {
		size_t p = start;
		while (p && stem[p - 1] == ' ') p--;
		if (!p || (stem[p - 1] != ')' && stem[p - 1] != ']')) break;
		char open = stem[p - 1] == ')' ? '(' : '[';
		size_t q = p - 1;
		while (q > 0 && stem[q - 1] != open) q--;
		if (!q) break;
		start = q - 1;
	}
	if (!cap) return;
	size_t len = end - start;
	if (len >= cap) len = utf8_floor(stem + start, cap - 1);
	memcpy(out, stem + start, len);
	out[len] = 0;
	while (len && out[len - 1] == ' ') out[--len] = 0;
}

// Extract the next "(...)" or "[...]" group from *cur. Returns false when none remain.
static PSX3D_COLD bool next_tag_group(const char **cur, const char **tok, size_t *tok_len)
{
	const char *p = *cur;
	while (*p == ' ') p++;
	if (*p != '(' && *p != '[') return false;
	char close = *p == '(' ? ')' : ']';
	const char *q = strchr(p + 1, close);
	if (!q) return false;
	*tok = p;
	*tok_len = (size_t)(q - p + 1);
	*cur = q + 1;
	return true;
}

static PSX3D_COLD bool tags_contain(const char *tags, const char *tok, size_t tok_len)
{
	const char *cur = tags, *g;
	size_t gl;
	while (next_tag_group(&cur, &g, &gl))
		if (gl == tok_len && !strncasecmp(g, tok, gl)) return true;
	return false;
}

static PSX3D_COLD void append_tag_suffix(char *title, size_t cap, const char *suffix)
{
	if (!cap || !suffix[0]) return;
	size_t blen = strlen(title), slen = strlen(suffix);
	if (blen + 1 + slen < cap) {
		title[blen] = ' ';
		memcpy(title + blen + 1, suffix, slen + 1);
		return;
	}
	if (slen + 2 >= cap) {
		size_t keep = slen < cap ? slen : utf8_floor(suffix, cap - 1);
		memcpy(title, suffix, keep);
		title[keep] = 0;
		return;
	}
	size_t bkeep = utf8_floor(title, cap - 1 - 1 - slen);
	while (bkeep && title[bkeep - 1] == ' ') bkeep--;
	if (bkeep) {
		title[bkeep++] = ' ';
	}
	memcpy(title + bkeep, suffix, slen + 1);
}

static PSX3D_COLD int title_order(const void *a, const void *b)
{
	const bb_library_game *const *x=a, *const *y=b;
	return strcasecmp((*x)->title, (*y)->title);
}

static PSX3D_COLD void disambiguate_row_titles(bb_library_row *r, const bb_system_t *s)
{
	if (r->n < 2) return;
	// The settled adapter often supplies distinct titles already in order.
	int i=1;
	while(i<r->n && strcasecmp(r->box[i-1].title,r->box[i].title)<0)i++;
	if(i==r->n)return;
	// Group equal titles without moving the catalog rows or scanning every pair.
	bb_library_game **order = malloc((size_t)r->n * sizeof(*order));
	if (!order) return;
	for (int i = 0; i < r->n; i++) order[i] = &r->box[i];
	qsort(order, r->n, sizeof(*order), title_order);
	for (int i = 0, ng; i < r->n; i += ng) {
		bb_library_game **group = order + i;
		ng = 1;
		while (i + ng < r->n && !strcasecmp(group[0]->title, group[ng]->title)) ng++;
		if (ng < 2 || !group[0]->title[0]) continue;
		// Check if tags differ across the group; drop tags common to every member.
		bb_catalog_item item;
		char stem[256], tags[BB_LIBRARY_TITLE], other_tags[BB_LIBRARY_TITLE];
		for (int a = 0; a < ng; a++) {
			bb_library_game *game = group[a];
			if (!bb_library_item(s, game->row, &item)) continue;
			item_stem(s, &item, stem, sizeof(stem));
			trailing_tags(stem, tags, sizeof(tags));
			if (!tags[0]) continue;
			char suffix[BB_LIBRARY_TITLE];
			size_t slen = 0;
			const char *cur = tags, *tok;
			size_t tlen;
			while (next_tag_group(&cur, &tok, &tlen)) {
				bool in_all = true;
				for (int b = 0; b < ng; b++) {
					if (b == a) continue;
					if (!bb_library_item(s, group[b]->row, &item)) { in_all = false; break; }
					item_stem(s, &item, stem, sizeof(stem));
					trailing_tags(stem, other_tags, sizeof(other_tags));
					if (!tags_contain(other_tags, tok, tlen)) { in_all = false; break; }
				}
				if (in_all) continue;
				size_t need = (slen ? 1 : 0) + tlen;
				if (slen + need >= sizeof(suffix)) continue;
				if (slen) suffix[slen++] = ' ';
				memcpy(suffix + slen, tok, tlen);
				slen += tlen;
			}
			suffix[slen] = 0;
			if (slen) append_tag_suffix(game->title, sizeof(game->title), suffix);
		}
	}
	free(order);
}

PSX3D_COLD int bb_library_build(bb_library_row *rows, int max_rows, bb_library_game *games, int max_games, int available,
 int *nrows, int *total, char *last_title, size_t title_cap, bb_library_prepare prepare)
{
 int count=0;
 *nrows=*total=0;
 if(title_cap)last_title[0]=0;
 if(max_rows<1 || max_games<1)return 0;
 u32 newest=0;
 bb_library_row *fav=&rows[(*nrows)++];
 *fav=(bb_library_row){.name="Favorites"};
 snprintf(fav->plate,sizeof(fav->plate),"FAVORITES");
 const bb_system_t *order[BB_MAX_SYSTEMS];
 unsigned n=bb_system_display_order(order,BB_MAX_SYSTEMS,true);
 for(unsigned i=0;i<n && *nrows<max_rows;i++) {
  const bb_system_t *s=order[i];
  int size=bb_system_library_count(s);
  if(size>available-count)continue; // never publish a partial system
  bb_library_row *r=&rows[(*nrows)++];
  *r=(bb_library_row){.system=s,.name=s->name,.box=games+count};
  snprintf(r->plate,sizeof(r->plate),"%s",s->name);
  for(char *c=r->plate;*c;c++)if(*c>='a' && *c<='z')*c-=32;
  for(int k=0;k<size && count<max_games;k++) {
   bb_catalog_item item;
   if(!bb_library_item(s,k,&item))continue;
   bb_library_key(s,&item);
   bb_library_game *b=&games[count++];
   if(prepare)prepare(b,s,k,&item,r->n+1);
   else bb_library_fill(b,s,k,&item);
   r->n++;(*total)++;
  }
  if(!r->n){(*nrows)--;continue;}
  disambiguate_row_titles(r,s);
  for(int k=0;k<r->n;k++) {
   bb_library_game *b=&r->box[k];
   if(b->last>newest){newest=b->last;ui_copy_text(last_title,title_cap,b->title);}
  }
 }
 return bb_library_favorites(fav,games,count,max_games);
}

// System rows occupy the prefix. Only the copies after it change on a star toggle.
PSX3D_COLD int bb_library_favorites(bb_library_row *fav, bb_library_game *games, int count, int max_games)
{
 fav->n=0;
 fav->box=games+count;
 int end=count;
 for(int i=0;i<end && count<max_games;i++)if(games[i].fav){games[count++]=games[i];fav->n++;}
 return count;
}
PSX3D_COLD bool bb_library_favorite(bb_library_game *games, int count, const bb_library_game *game)
{
 bb_catalog_item item;
 int row=bb_library_resolve(game,&item);
 if(row<0)return false;
 bb_library_key(game->system,&item);
 bool on=playlog_toggle_favourite(item.key);
 for(int i=0;i<count;i++)if(games[i].system==game->system && games[i].row==game->row)games[i].fav=on;
 return true;
}
PSX3D_COLD bool bb_library_launch(const bb_library_game *game, char *path, size_t cap, const char **why, int *live_row)
{
 *why=BB_LIBRARY_LAUNCH_GONE;
 bb_catalog_item item;
 int row=bb_library_resolve(game,&item);
 if(live_row)*live_row=row;
 if(row<0)return false;
 bool ok=bb_library_launch_row(game->system,row,&item,path,cap);
 if(!ok && item.discs>1)*why=BB_LIBRARY_LAUNCH_DISCS;
 return ok;
}
