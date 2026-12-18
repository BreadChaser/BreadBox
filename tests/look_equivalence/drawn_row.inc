/* A tap on a card row where the last drawn frame put it: the row's target from the trace (card coordinates), turned
 * by the Room's tilt and moved by the card's slide, as the screen shows it. Included by the pause fixtures. */
float ui_card_progress(void);
static int touch_row=-1;   /* a 't' in the script taps this row as last drawn; -1: fake_touch as set */
static touchPosition drawn_row_point(int row)
{
 const char *at=strstr(last_trace,"\"targets\":[");assert(at);at+=strlen("\"targets\":[");
 int id,x,y,w,h,used;
 while(sscanf(at,"[%d,%d,%d,%d,%d]%n",&id,&x,&y,&w,&h,&used)==5) {
  if(id==row) {
   const float a=ui_card_tilt(),mx=UI_CARD_X+UI_CARD_W/2.0f,my=UI_CARD_Y+UI_CARD_H/2.0f;
   const float dx=x+w/2.0f-mx,dy=y+h/2.0f-my;
   const float sx=mx+dx*cosf(a)-dy*sinf(a),sy=my+dx*sinf(a)+dy*cosf(a)+(1.0f-ui_card_progress())*UI_MOTION_CARD_TRAVEL;
   return (touchPosition){(u16)lroundf(sx),(u16)lroundf(sy)};
  }
  at+=used;if(*at==',')at++;
 }
 fprintf(stderr,"row %d is not drawn: %s\n",row,last_trace);assert(!"tapped row drawn");return (touchPosition){0,0};
}
static void drawn_row_touch(void){if(touch_row>=0)fake_touch=drawn_row_point(touch_row);}
