/* Index zero is Automatic. Online fronts precede files, then the browser. */
#include <stddef.h>
#include <string.h>
#include "box_picker.h"

static const char *art_leaf(const char *path)
{
 const char *p=strrchr(path,'/');
 if(!p)return path;
 if(p-path>=7 && !strncmp(p-7,"/covers",7))return p-6;
 return p+1;
}
const char *art_name(const box_choices *c,int face,int index)
{
 if(!index)return "Automatic";
 if(face==BOX_FRONT){
  if(index<=c->count)return c->matches[index-1];
  index-=c->count;
 }
 return index<=c->faces[face].count ? art_leaf(c->faces[face].files[index-1]) : "Browse SD card";
}
int art_total(const box_choices *c)
{
 return c->faces[c->face].count+(c->face==BOX_FRONT?c->count:0)+2;
}
void art_path(box_choices *c,int index)
{
 c->index=index;
 int n=c->face==BOX_FRONT?c->count:0;
 if(index==0 || index==art_total(c)-1)c->selected[0]=0;
 else strcpy(c->selected,index<=n?c->online[index-1]:c->faces[c->face].files[index-n-1]);
}

#ifdef __3DS__
#include <stdlib.h>
#include "settings_turn.h"
#include "app_input.h"
#include "ui.h"
#include "bb_text.h"
const char *box_loading(void)
{
 const char *s=bb_text("box.loading");
 return s && *s?s:"Loading picture.";
}
bool box_wait(box_choices *c,void (*top)(void *),void *s,bb_later_task *task)
{
 while(!bb_later_done(task)){
  bool active=bb_settings_turn() && bb_settings_visible();
  if(active)input_poll();
  if(!active || (task->fn==box_read_preview && (input_keys_down()&KEY_B))){
   __atomic_store_n(&c->stop,1,__ATOMIC_RELEASE);
   bb_later_finish(task);
   return false;
  }
  ui_menu_read_frame(task->fn==box_read_preview?box_loading():"Box art",top,s);
 }
 return true;
}
bool box_work(box_choices *c,void (*top)(void *),void *s,void (*fn)(void *))
{
 c->stop=0;
 bb_later_task task={.fn=fn,.arg=c};
 bb_later_do_first(&task);
 return box_wait(c,top,s,&task) && c->ok && bb_settings_visible();
}
void box_tick(box_choices *c,bb_later_task *task,int index)
{
 if(task->fn){
  if(c->index!=index)__atomic_store_n(&c->stop,1,__ATOMIC_RELEASE);
  if(!bb_later_done(task))return;
  if(c->stop)c->index=-1;
  c->stop=0;
  task->fn=NULL;
  if(c->index==index && c->ok)c->target.show(c->face,c->packed,false);
  free(c->packed);c->packed=NULL;
 }
 if(index==c->index)return;
 art_path(c,index);
 c->target.show(c->face,NULL,index==0 && c->faces[c->face].current);
 if(!*c->selected && !(index==0 && c->faces[c->face].current))return;
 *task=(bb_later_task){.fn=box_read_preview,.arg=c};
 bb_later_do_first(task);
}
#endif

const char *art_label(int index,void *arg)
{
 box_choices *c=arg;
 return art_name(c,c->face,index);
}
