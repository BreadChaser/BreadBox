#include "point_picture.inc"

bool history_choose(const char *group,const char *path,const char *ext,
 hist_probe probe,hist_picker pick,hist_entry_t *out)
{
 if(!pick)return history_older(group,path,out,1,probe)>0;
 hist_entry_t *list=malloc(2*HIST_RING*sizeof *list);
 if(!list)return false;
 int n=history_older(group,path,list,2*HIST_RING,probe);
 int i=n>0?pick(list,n,history_picture):-1;
 bool ok=false;
 if(i>=0 && i<n && strlen(path)<sizeof out->path){
  strcpy(out->path,path);
  ok=probe(list+i,false,true) && probe(out,true,true) &&
     history_keep_current(group,path,ext,out->when,list[i].path,HIST_RESTORE);
  if(ok)*out=list[i];
 }
 free(list);return ok;
}
