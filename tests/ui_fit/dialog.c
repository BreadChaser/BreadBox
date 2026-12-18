/* The launch Notice and question wrapper, using measured 3DS advances and
 * the real list layout. Only painting is stubbed. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "r15_screens.h"
#include "theme_assets.h"
#include "question_text.h"
#include "ui_words.h"

static int side;
static float advance[128];
static bb_theme_pack room = { .bottom = { .border_width=4, .row_height=23, .rule_offset_y=34 } };
int config_rail_side(void) { return side; }
const bb_theme_pack *theme_pack_active(void) { return &room; }
const bb_theme_pack *theme_pack_builtin(bb_theme_base base) { (void)base; return &room; }
bool theme_assets_has_tex(bb_theme_tex_slot slot) { (void)slot; return false; }
float r15_dialog_measure(const char *s)
{
 float width=0;
 for (;*s;s++) { unsigned c=(unsigned char)*s; assert(c<128 && advance[c]>0); width+=advance[c]; }
 return width*R15_SCR_ROW_FONT;
}
static r15_dialog_t drawn;
#define error_bar NULL
#define r15_dialog_draw(d,...) (drawn=*(d))
#include "../../app/ui/components/main.inc"

int main(void)
{
 for(int c=32;c<127;c++)assert(scanf("%f",&advance[c])==1);
 const char *messages[]={
  "Could not read this game's saves. Check the SD card.",
  Q_HOLD_NAME_USED_BODY,Q_OLD_SAVE_TAKEN_BODY,Q_OTHER_SAVE_BODY,Q_COPIES_BODY,Q_WHOSE_ALONE,
  Q_WITHOUT_BODY,Q_FULL_BODY,Q_HOLD_BODY,Q_EARLIER_FLAT,Q_EARLIER_FAILED,Q_UNREADABLE_BODY,
  UI_CONTINUE_LOAD_FAILED,UI_CONTINUE_OVER_FAILED,UI_CONTINUE_BIOS_MISSING,UI_PC_RESTORE_FAILED,
  UI_PC_SAVE_FAILED,UI_REWIND_RESTART_TO_CONTINUE
 };
 for(side=0;side<2;side++){
  r15_frame_geo f;r15_frame_active(&f);
  r15_list_geo list;r15_bar_card_layout(&room,&f,false,&list);
  assert(side ? list.text_right<=f.rail.x : list.text_x>=f.rail.x+f.rail.w);
  for(unsigned i=0;i<sizeof messages/sizeof *messages;i++){
   char input[512];
   snprintf(input,sizeof input,"%s%s",i ? "Notice\n" : "",messages[i]);
   draw_message(input);
   assert(drawn.pages==1 && drawn.n<=list.visible_rows);
   char full[512]="";
   for(int j=0;j<drawn.n;j++){
    assert(list.text_x+r15_dialog_measure(drawn.line[j])<=list.text_right);
    if(j)strcat(full," ");
    strcat(full,drawn.line[j]);
   }
   assert(!strcmp(full,messages[i]));
  }
 }
 puts("PASS mirrored Notice and question rows, measured font");
}
