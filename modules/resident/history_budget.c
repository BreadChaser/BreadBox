/* Global history capacity, including live Quick files. The list of
 * candidates for deletion contains only actual history entries. */
#include "history_budget.h"
#include "bb_paths.h"
#include "safefile.h"
#include <errno.h>
#include <string.h>
#include <strings.h>
#ifdef BB_RESIDENT_MODULE_BUILD
extern void *mod_realloc(void *,size_t);
extern void mod_free(void *);
#else
#define mod_realloc realloc
#define mod_free free
#endif

/* Only visit the known directory levels. Collect child directory names before
 * recursing so at most one directory handle is open at a time, and prefer the
 * batched FSDIR_Read callback (no per-entry stat) when provided. */
typedef struct {
 int depth;
 bool folders,oom;
 unsigned long long *bytes;
 char *names;
 size_t used,cap;
} quick_visit_ctx;

/* 0 ignore, 1 candidate Quick file, 2 candidate child directory. */
static int quick_want(const char *name,int depth,bool folders)
{
 if(name[0]=='.')return 0;
 if(folders) {
  if(depth==3)return !strcasecmp(name,"Quick.state")?1:0;
  if(depth==2)return !strncmp(name,"Slot ",5)?2:0;
  if(depth)return 2;
  /* Only the system folders: on a card "Saves" is also the 0.9.5 "saves" folder, and a copied game folder is not ours. */
  for(const char *sys=BBP_SYSTEM_FOLDERS;*sys;sys+=strlen(sys)+1)
   if(!strcasecmp(name,sys))return 2;
  return 0;
 }
 const char *ext=strrchr(name,'.');
 if(ext && !strcasecmp(ext,depth?".state12":".st12"))return 1;
 return !depth && (!strcmp(name,"gb") || !strcmp(name,"gba") || !strcmp(name,"nes"))?2:0;
}

static bool quick_visit(const char *name,bool is_dir,unsigned long long size,void *arg)
{
 quick_visit_ctx *v=arg;
 int want=quick_want(name,v->depth,v->folders);
 if(want==1) {
  if(!is_dir)*v->bytes+=size;
  return true;
 }
 if(want!=2 || !is_dir)return true;
 size_t add=strlen(name)+1;
 if(v->used+add>v->cap) {
  size_t next=v->cap?v->cap*2:256;
  while(next<v->used+add)next*=2;
  char *grown=mod_realloc(v->names,next);
  if(!grown){v->oom=true;return false;}
  v->names=grown;v->cap=next;
 }
 memcpy(v->names+v->used,name,add);
 v->used+=add;
 return true;
}

static int quick_list_posix(const bb_budget_io *io,char *path,quick_visit_ctx *v)
{
 size_t base=strlen(path);
 DIR *d=io->open_dir(path);
 if(!d)return io->error()==ENOENT?0:-1;
 bool ok=true;
 struct dirent *de;
 while((de=io->next(d,path))) {
  int want=quick_want(de->d_name,v->depth,v->folders);
  if(!want)continue;
  struct stat st;
  ok=io->join(path,SAFE_PATH_CAP,path,de->d_name) && !io->info(path,&st);
  path[base]=0;
  if(!ok || !quick_visit(de->d_name,S_ISDIR(st.st_mode),
      S_ISREG(st.st_mode)?(unsigned long long)st.st_size:0ULL,v)){ok=false;break;}
 }
 if(!de && io->error())ok=false;
 return !io->close_dir(d,path) && ok?1:-1;
}

static bool quick_dir(const bb_budget_io *io,char *path,int depth,bool folders,unsigned long long *bytes)
{
 quick_visit_ctx v={.depth=depth,.folders=folders,.bytes=bytes};
 int rc=io->list_dir?io->list_dir(path,quick_visit,&v):quick_list_posix(io,path,&v);
 bool ok=rc>=0 && !v.oom;
 if(ok && rc>0 && v.used) {
  size_t base=strlen(path);
  for(size_t off=0;ok && off<v.used;off+=strlen(v.names+off)+1) {
   ok=io->join(path,SAFE_PATH_CAP,path,v.names+off) && quick_dir(io,path,depth+1,folders,bytes);
   path[base]=0;
  }
 }
 mod_free(v.names);
 return ok;
}

bool mod_history_quick(const bb_budget_io *io,bool folders,unsigned long long *bytes)
{
 char *path=mod_realloc(NULL,SAFE_PATH_CAP);
 if(!path)return false;
 strcpy(path,folders?BB_PROGRESS_ROOT:BBP_STATES_DIR);
 bool ok=quick_dir(io,path,0,folders,bytes);
 mod_free(path);
 return ok;
}

#ifdef BB_RESIDENT_MODULE_BUILD
#include "../../app/ui/history_retention.h"
#endif
static bool trim_card(const bb_budget_io *io,hist_entry_t *all, int n, int i, bool *clean, bool sidecars)
{
	hist_entry_t *e = &all[i];
	int same = 0, limit = e->kind == HIST_CARD_SESSION ? 1 : e->kind == HIST_CARD_DAY ? HIST_CARD_DAYS : HIST_CARD_PINS;
	bool twin_day = false;
	for (int j = 0; j < n; j++) {
		if (!(j % 32) && !io->permit()) return false;
		if (j == i || !all[j].path[0] || all[j].kind != e->kind || strcmp(all[j].ext, e->ext)) continue;
		same += j < i;
		/* Keep the first card from a day. */
		twin_day |= e->kind == HIST_CARD_DAY && j > i && day_of(all[j].when) == day_of(e->when);
	}
	if (same >= limit || twin_day) {
		if (io->discard(e, sidecars)) e->path[0] = 0;
		else *clean = false;
	}
	return true;
}

/* State history makes room one entry at a time. Protected copies and the
 * battery ring use their own retention. */
bool mod_history_entries(const bb_budget_io *io,hist_entry_t *all, int n, const char *keep, const char *spare, bool sidecars)
{
	bool clean = true;
	int battery_count = 0;
	long battery_left = HIST_BATTERY_BYTES;
	state_ring states = {0};
	hist_kind_t added = HIST_KINDS;
	for (int i = 0; i < n; i++) {
		if (!io->permit()) return false;
		hist_entry_t *e = &all[i];
		bool spared = spare && !strcmp(e->path, spare);
		if (hist_is_card(e->kind)) {
			if (!spared && !trim_card(io,all, n, i, &clean, sidecars)) return false;
		} else if (!e->archive_held) {
			bool fresh = !strcmp(e->path, keep);
			if (strcmp(e->ext,".sav")) {
				if (fresh) added = e->kind;
				state_ring_note(&states, e, fresh || spared);
			} else if (battery_ring_full(&battery_count, &battery_left, e->size) && !fresh && !spared) {
				if (io->discard(e, true)) e->path[0] = 0;
				else clean = false;
			}
		}
	}
	hist_entry_t *victim = state_ring_victim(&states, added);
	return (!victim || io->discard(victim, true)) && clean;
}

bool mod_history_trim(const bb_budget_io *io,const char *keep,const char *spare,const char *parent,
                      time_t t,unsigned long long *bytes)
{
	DIR *d = io->open_dir(parent);
	if (!d)
		return false;
	budget_t *all = NULL;
	int n = 0, cap = 0, groups = 0;
	unsigned long long total = *bytes;
	unsigned long long held_bytes = 0;

	struct dirent *de;
	bool complete = true;
	while ((de = io->next(d,parent))) {
        if(!io->permit()){io->close_dir(d,parent);mod_free(all);return false;}
		int m, rank = 0;
		if (de->d_name[0] == '.' || io->removed(parent,de->d_name))
			continue;
		char dir[600];
		struct stat st;
		if (!io->join(dir, sizeof(dir), parent, de->d_name) || io->info(dir, &st)) {
			complete = false;
			break;
		}
		if (!S_ISDIR(st.st_mode))
			continue;
		char marker[SAFE_PATH_CAP];
		bool held = !io->marker(dir, marker), group_complete;
		hist_entry_t *g = io->scan(dir, &m, &group_complete, &held, NULL);
		if (!group_complete) {
			mod_free(g);
			complete = false;
			break;
		}
		time_t newest = 0;
		for (int i = 0; i < m; i++)
			if (!hist_is_card(g[i].kind) && g[i].when > newest)
				newest = g[i].when;
		for (int i = 0; i < m; i++) {
            if(!io->permit()){mod_free(g);io->close_dir(d,parent);mod_free(all);return false;}
			if (hist_is_card(g[i].kind))
				continue;
			if (g[i].archive_held) {
				held_bytes += (unsigned long long)g[i].size;
				continue;
			}
			if (n == cap) {
				budget_t *more = mod_realloc(all, (cap = cap ? cap * 2 : 32) * sizeof(*all));
				if (!more) {
					complete = false;
					break;
				}
				all = more;
			}
			all[n++] = (budget_t){ g[i], groups, budget_priority(g[i].kind, rank++, t - newest), held };
			total += (unsigned long long)g[i].size;
		}
		mod_free(g);
		if (!complete)
			break;
		groups++;
	}
	if (!de && io->error())
		complete = false;
	if (io->close_dir(d,parent))
		complete = false;
	if (!complete) {
		mod_free(all);
		return false;
	}
	/* Count held copies when they fit. Once they fill the budget by
	 * themselves, pruning ordinary history cannot fix that overrun. */
	bool held_counted = held_bytes < HIST_BUDGET;
	if (!held_counted) held_bytes = 0;
	total += held_bytes;
		while (total > HIST_BUDGET) {
            if(!io->permit()){mod_free(all);return false;}
			int victim = -1, priority = 4;
			for (int i = 0; i < n; i++) {
                if(!(i%32) && !io->permit()){mod_free(all);return false;}
				budget_t *b = &all[i];
				if (!b->e.path[0] || (keep && !strcmp(b->e.path, keep)) || (spare && !strcmp(b->e.path, spare)))   /* a spared file stays, and its bytes stay in the total */
					continue;
				/* Held copies can use their own game's space. If the ordinary
				 * entries fit on their own, leave other games alone. */
				if (held_bytes && total - held_bytes <= HIST_BUDGET && (!b->pending || !b->e.size))
					continue;
                int rank = b->priority;
                if (rank < priority || (rank == priority && budget_older(b, &all[victim]))) {
                    victim = i;
                    priority = rank;
                }
			}
			if (victim < 0)
				break;
			if (io->discard(&all[victim].e,true)) total -= (unsigned long long)all[victim].e.size;
			all[victim].e.path[0] = 0;
		}
	mod_free(all);
 *bytes=total;
 return held_counted && total<=HIST_BUDGET;
}
