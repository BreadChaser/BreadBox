/* Own the selected catalog row before a worker rebuilds its launch path. */
static void continue_release(void *arg)
{
 game_t *g=arg;free(g->cover_key);
 for(int d=0;d<g->ndiscs;d++)free(g->discs[d]);
 free(g);
}
static bool continue_resolve(void *arg,char *path,size_t cap)
{
 return library_launch_path(arg,path,cap)!=NULL;
}
static __attribute__((noinline, optimize("Oz"), section(".bb_menu.text.continue_copy")))
bool continue_copy(const game_t *match, bb_path_snapshot *out)
{
 game_t *copy=calloc(1,sizeof(*copy));if(!copy)return false;
 copy->ndiscs=match->ndiscs;copy->cover_key=strdup(match->cover_key?match->cover_key:match->title);
 bool ok=copy->cover_key!=NULL;
 for(int d=0;d<copy->ndiscs;d++){
  copy->discs[d]=strdup(match->discs[d]);copy->disc_no[d]=match->disc_no[d];
  ok=ok && copy->discs[d]!=NULL;
 }
 if(!ok){continue_release(copy);return false;}
 *out=(bb_path_snapshot){.data=copy,.resolve=continue_resolve,.release=continue_release};return true;
}

static __attribute__((noinline, optimize("Oz"))) bool continue_capture(
 const char *title,const char *key,bb_path_snapshot *out)
{
 if(!title || !*title)return false;
 /* A generated playlist can be rebuilt only from the settled library.
  * Never substitute a different disc set with the same displayed title. */
 const game_t *match=NULL;
 for(int i=0;i<library_count();i++){
  const game_t *g=library_get(i);
  if(strcmp(g->title,title) || (key && *key && (!g->cover_key || strcmp(g->cover_key,key))))continue;
  if(match)return false;
  match=g;
 }
 return match && continue_copy(match,out);
}
