/* The sheet has returned. Rebuild just the chosen group, including its
 * playthrough binding, without opening a second picker over this image. */
#include "restore_internal.h"
#include "question_text.h"
#include <string.h>

static bool matches(const hist_entry_t *a,const hist_entry_t *b)
{
 return a->when==b->when && a->kind==b->kind && a->size==b->size &&
  !strcmp(a->ext,b->ext) && !strcmp(a->path,b->path);
}

static bool confirm(const restore_io *io,const card_copy_t *card,time_t when)
{
 char date[40],body[224],label[96];
 const char *answers[]={Q_CANCEL+3,card?"Put it back":Q_PUT_BACK+3};
 io->age(date,sizeof date,when);
 if(card){
  io->format(label,sizeof label,"Card %s - %s",card->label+12,io->kind(card->e.kind));
  io->format(body,sizeof body,"The game restarts with %s (%s). The card as it is now and the game as it is now are kept in the backups.",label,date);
 }else{
  io->format(body,sizeof body,"%s (%s)\n" Q_PUT_BACK_HOLD_BODY,Q_EARLIER,date);
 }
 return io->ask(card?"Put this memory card back?":Q_PUT_BACK_TITLE,body,answers,2,0)==1;
}

/* Use the same three sources, order and completion marker as
 * Start over. A cut after publication must never boot from the old card. */
static bool retire_points(const restore_io *io,const backup_request *r)
{
 hist_entry_t files[3]={0};
 char previous[SAFE_PATH_CAP],picture[SAFE_PATH_CAP];
 const char *suffix[]={".bak",".tmp",""};
 for(int i=0;i<3;i++){
  hist_entry_t *e=files+i;
  int len=io->format(e->path,sizeof e->path,"%s%s",r->current,suffix[i]);
  if(len<0 || len>=(int)sizeof e->path)return false;
  e->kind=HIST_EXIT;
  r->probe(e,true,false);
 }
 io->format(previous,sizeof previous,"%s.thm.bak",r->current);
 io->format(picture,sizeof picture,"%s.thm",r->current);
 const hist_copy copies[]={
  {files[0].path,previous,files[0].kind,files[0].when},
  {files[1].path,NULL,HIST_EXIT,files[1].when},
  {files[2].path,picture,HIST_RESTORE,files[2].when}
 };
 return io->archive(r->group,".sta",copies,3,NULL);
}

static unsigned card(const restore_io *io,restore_job *job)
{
 card_copy_t *list;
 int count;
 io->reader.cards(&list,&count);
 unsigned result=0;
 for(int i=0;i<count;i++){
  if(!matches(&list[i].e,job->choice) || io->saves(list+i)<0)continue;
  if(!confirm(io,list+i,list[i].e.when))result=1;
  else result=job->committed=retire_points(io,job->request);
  break;
 }
 io->reader.release(list);
 return result;
}

static bool point(const restore_io *io,const backup_request *r,const hist_entry_t *choice)
{
 hist_entry_t current={0};
 if(strlen(r->current)>=sizeof current.path)return false;
 strcpy(current.path,r->current);
 return r->probe(&current,true,true) &&
  io->keep(r->group,r->current,r->ps1?".sta":".state10",current.when,choice->path,HIST_RESTORE);
}

/* The runner serializes the live core after the board closes. Remember the
 * sequence before that call, without borrowing the board's stack strings. */
typedef struct restore_guard {
 char group[SAFE_PATH_CAP],current[SAFE_PATH_CAP],target[sizeof(((hist_entry_t *)0)->path)];
 hist_probe probe;
 unsigned seq;
} restore_guard;

static bool arm(const restore_io *io,restore_job *job)
{
 const backup_request *r=job->request;
 hist_entry_t newest={0};
 restore_guard *g;
 if(strlen(r->group)>=sizeof g->group || strlen(r->current)>=sizeof g->current ||
    io->list(r->group,false,&newest,1)<0 || !(g=io->allocate(sizeof *g)))return false;
 strcpy(g->group,r->group);
 strcpy(g->current,r->current);
 strcpy(g->target,job->choice->path);
 g->probe=r->probe;
 g->seq=newest.seq;
 job->guard=g;
 return true;
}

static bool protected_load(const restore_io *io,restore_job *job)
{
 restore_guard *g=job->guard;
 hist_entry_t newest;
 if(strcmp(g->target,job->choice->path))return false;
 int n=io->list(g->group,false,&newest,1);
 if(n<0)return false;
 if(n && newest.seq>g->seq && newest.kind==HIST_RESTORE)
  return g->probe(&newest,false,true);
 /* A copy of the selected Continue cannot protect the live game. */
 if(!strcmp(g->current,g->target))return false;
 /* The core failed to write or reused a recent Continue on Old 3DS. */
 backup_request r={.group=g->group,.current=g->current,.probe=g->probe,.ps1=true};
 return point(io,&r,job->choice);
}

static unsigned battery(const restore_io *io,restore_job *job)
{
 if(!job->ram || !job->size || job->choice->size!=(long)job->size)return 0;
 if(!confirm(io,NULL,job->choice->when))return 1;
 if(!io->flush())return 1; /* flush reports its own failure */
 const char *path=job->battery,*source=job->choice->path;
 size_t n=job->size;
 void *copy=io->allocate(n);
 safe_format_t fmt={.size=n};
 job->committed=copy && io->read(source,copy,n)==SAFE_NAME_PRESENT &&
  io->verify(path,job->ram,n) &&
  io->keep(job->request->group,path,".sav",0,source,HIST_CARD_PIN) &&
  io->aside(HIST_RESTORE) &&
  (!io->seal || io->seal(path,job->ram,n,copy,n)) &&
  io->restore(path,&fmt,copy,NULL,NULL);
 if(job->committed)memcpy(job->ram,copy,n);
 io->reader.release(copy);
 return job->committed;
}

unsigned restore_entry(const bb_overlay_imports *imports,void *arg)
{
 if(!imports || imports->abi!=RESTORE_ABI || imports->size!=sizeof(restore_io) || !imports->table || !arg)return 0;
 const restore_io *io=imports->table;
 restore_job *job=arg;
 if(job->guard)return job->committed=protected_load(io,job);
 const backup_request *r=job->request;
 if(!r || !job->choice)return 0;
 if(job->game && r->ps1)return card(io,job);
 if(r->ps1 && !strcmp(job->choice->path,r->current)){
  hist_entry_t live=*job->choice;
  return job->committed=r->probe(&live,true,true) && live.when==job->choice->when && arm(io,job);
 }
 hist_entry_t *list=io->allocate(BACKUP_BATTERIES*sizeof *list);
 if(!list)return 0;
 int n=job->game?io->reader.batteries(r->group,".sav",list,BACKUP_BATTERIES):
  io->reader.points(r->group,r->current,list,BACKUP_STATES,r->probe);
 bool found=false;
 for(int i=0;i<n;i++)if(matches(list+i,job->choice)){
  found=job->game || r->probe(list+i,false,true);
  break;
 }
 io->reader.release(list);
 if(!found)return 0;
 if(job->game)return battery(io,job);
 job->committed=r->ps1?arm(io,job):point(io,r,job->choice);
 return job->committed;
}
