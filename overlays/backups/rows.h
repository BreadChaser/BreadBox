#pragma once
/* A window of five records. An empty group takes one line, but never
 * receives focus. Repeat the heading when a group scrolls past the top. */
enum { SHEET_LINES=5, SHEET_WIDTH=227, SHEET_FIRST=55, SHEET_STEP=36,
       SHEET_GROUP_GAP=14, SHEET_HIT=16, SHEET_AGE_WIDTH=78 };
typedef struct { int points,copies,sel,first; } sheet_cursor;

/* Only calendar stamps have two spaces between the date and clock.
 * Keep relative ages whole and leave the detail view its full stamp. */
static inline void sheet_age(char *age)
{
 for(;*age;age++)
  if(age[0]==' ' && age[1]==' '){*age=0;break;}
}

static inline int sheet_line(const sheet_cursor *c,int row)
{ return row+(!c->points && row>=0); }

static inline int sheet_row(const sheet_cursor *c,int line)
{
 int i=line-!c->points;
 return i>=0 && i<c->points+c->copies?i:-1;
}

static inline int sheet_y(const sheet_cursor *c,int line)
{
 int split=c->points?c->points:1;
 return SHEET_FIRST+(line-c->first)*SHEET_STEP+
  (c->first<split && line>=split?SHEET_GROUP_GAP:0);
}

static inline void sheet_move(sheet_cursor *c,int delta)
{
 int n=c->points+c->copies;
 if(!n)return;
 int i=c->sel+delta;
 c->sel=i<0?0:i>=n?n-1:i;
 int line=sheet_line(c,c->sel);
 if(line<c->first)c->first=line;
 if(line>=c->first+SHEET_LINES)c->first=line-SHEET_LINES+1;
 /* Keep the empty Game saves line reachable after a long state history. */
 if(!c->copies && c->sel==n-1 && line>=SHEET_LINES-1)c->first=line-SHEET_LINES+2;
}

static inline int sheet_hit(const sheet_cursor *c,int x,int y)
{
 if(x<0 || x>=SHEET_WIDTH)return -1;
 for(int i=c->first;i<c->first+SHEET_LINES;i++){
  int d=sheet_y(c,i)-y;
  if(d>-SHEET_HIT && d<=SHEET_HIT)return sheet_row(c,i);
 }
 return -1;
}
