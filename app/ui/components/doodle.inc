// The page drawings' look (doodle.c): the layer under the writing, the pencil button in the sheet's corner, and the
// tray that stands in for the button bar while drawing. Every size is a ui_style.h token; colours are the paper's.

// A pencil along the slant, its middle at (cx, cy), len long: graphite point, sharpened wood, body, metal band.
static PSX3D_COLD void pencil_shape(float cx, float cy, float len, u32 ink, u32 wood, u32 band, float z)
{
 const float ux=UI_DOODLE_DIAG,uy=-UI_DOODLE_DIAG,nx=UI_DOODLE_DIAG,ny=UI_DOODLE_DIAG,h=len*UI_DOODLE_PEN_W;
 const float tx=cx-ux*len*UI_LOOK_HALF,ty=cy-uy*len*UI_LOOK_HALF,ex=cx+ux*len*UI_LOOK_HALF,ey=cy+uy*len*UI_LOOK_HALF;
 const float cone=len*UI_DOODLE_PEN_CONE,point=len*UI_DOODLE_PEN_POINT,band_at=len*UI_DOODLE_PEN_BAND;
 const float ax=tx+ux*cone,ay=ty+uy*cone,px=tx+ux*point,py=ty+uy*point,hp=h*UI_DOODLE_PEN_POINT/UI_DOODLE_PEN_CONE;
 C2D_DrawTriangle(px+nx*hp,py+ny*hp,wood,ax+nx*h,ay+ny*h,wood,ax-nx*h,ay-ny*h,wood,z);
 C2D_DrawTriangle(px+nx*hp,py+ny*hp,wood,ax-nx*h,ay-ny*h,wood,px-nx*hp,py-ny*hp,wood,z);
 C2D_DrawTriangle(tx,ty,ink,px+nx*hp,py+ny*hp,ink,px-nx*hp,py-ny*hp,ink,z);
 C2D_DrawTriangle(ax+nx*h,ay+ny*h,ink,ex+nx*h,ey+ny*h,ink,ex-nx*h,ey-ny*h,ink,z);
 C2D_DrawTriangle(ax+nx*h,ay+ny*h,ink,ex-nx*h,ey-ny*h,ink,ax-nx*h,ay-ny*h,ink,z);
 const float bx=tx+ux*band_at,by=ty+uy*band_at;
 C2D_DrawLine(bx+nx*h,by+ny*h,band,bx-nx*h,by-ny*h,band,UI_DOODLE_PEN_BAND_W,z+UI_Z_STEP);
}

#ifndef __3DS__
// The eraser: a block along the slant, the half that rubs filled, the sleeve drawn round.
static PSX3D_COLD void eraser_shape(float cx, float cy, u32 ink, float z)
{
 const float ux=UI_DOODLE_DIAG,uy=-UI_DOODLE_DIAG,nx=UI_DOODLE_DIAG,ny=UI_DOODLE_DIAG;
 const float l=UI_DOODLE_ERASER_L*UI_LOOK_HALF,h=UI_DOODLE_ERASER_W;
 const float x0=cx-ux*l,y0=cy-uy*l,x1=cx+ux*l,y1=cy+uy*l;
 C2D_DrawTriangle(x0+nx*h,y0+ny*h,ink,cx+nx*h,cy+ny*h,ink,cx-nx*h,cy-ny*h,ink,z);
 C2D_DrawTriangle(x0+nx*h,y0+ny*h,ink,cx-nx*h,cy-ny*h,ink,x0-nx*h,y0-ny*h,ink,z);
 C2D_DrawLine(cx+nx*h,cy+ny*h,ink,x1+nx*h,y1+ny*h,ink,UI_DOODLE_LINE,z);
 C2D_DrawLine(x1+nx*h,y1+ny*h,ink,x1-nx*h,y1-ny*h,ink,UI_DOODLE_LINE,z);
 C2D_DrawLine(x1-nx*h,y1-ny*h,ink,cx-nx*h,cy-ny*h,ink,UI_DOODLE_LINE,z);
}

// Undo: an arrow over the top from right to left, its head pointing down.
static PSX3D_COLD void undo_shape(float cx, float cy, u32 ink, float z)
{
 const float r=UI_DOODLE_UNDO_R,h=UI_DOODLE_UNDO_HEAD;
 for(int k=UI_LOOK_ZERO;k<UI_DOODLE_UNDO_STEPS;k++) {
  const float a=UI_DOODLE_PI*k/UI_DOODLE_UNDO_STEPS,b=UI_DOODLE_PI*(k+UI_LOOK_ONE)/UI_DOODLE_UNDO_STEPS;
  C2D_DrawLine(cx+r*cosf(a),cy-r*sinf(a),ink,cx+r*cosf(b),cy-r*sinf(b),ink,UI_DOODLE_LINE,z);
 }
 C2D_DrawTriangle(cx-r-h,cy,ink,cx-r+h,cy,ink,cx-r,cy+h*UI_LOOK_TWO,ink,z);
}
#endif

static const Tex3DS_SubTexture layer_sub[UI_LOOK_TWO]={
 {UI_DOODLE_TILE_W,BAR_TOP,UI_LOOK_ZERO,UI_LOOK_ONE,UI_LOOK_ONE,UI_DOODLE_TEX_BOTTOM},
 {UI_DOODLE_TILE2_W,BAR_TOP,UI_LOOK_ZERO,UI_LOOK_ONE,UI_LOOK_ONE,UI_DOODLE_TEX_BOTTOM}};

PSX3D_COLD void doodle_layer(float ink_z)
{
 if(!take_page())return;
 u32 ink,paper_col;
 const bool room=theme_is_room();
#ifdef __3DS__
 const bb_theme_pack *pack=theme_pack_active();
 if(pack){ink=pack->colors.ink;paper_col=pack->colors.surface;}
 else{paper_t p;ui_card_paper(&p);ink=p.ink;paper_col=p.paper;}
#else
 paper_t p;
 ui_card_paper(&p);
 ink=p.ink;
 paper_col=p.paper;
#endif
 if(S.tex_ok && S.has_ink) {   /* colour only: its clear texels must not hide what is drawn later under its depth */
  C2D_Flush();
  C3D_AlphaTest(false,GPU_ALWAYS,UI_LOOK_ZERO);
  C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_COLOR);
  C2D_ImageTint tint;
  C2D_PlainImageTint(&tint,theme_alpha(ink,room?UI_DOODLE_ALPHA_ROOM:UI_DOODLE_ALPHA_LIST),UI_LOOK_ONE);
  C2D_DrawImageAt((C2D_Image){&S.tex[UI_LOOK_ZERO],&layer_sub[UI_LOOK_ZERO]},UI_LOOK_ZERO,UI_LOOK_ZERO,ink_z,&tint,UI_LOOK_ONE,UI_LOOK_ONE);
  C2D_DrawImageAt((C2D_Image){&S.tex[UI_LOOK_ONE],&layer_sub[UI_LOOK_ONE]},UI_DOODLE_TILE_W,UI_LOOK_ZERO,ink_z,&tint,UI_LOOK_ONE,UI_LOOK_ONE);
  C2D_Flush();
  C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_ALL);
 }
 float cx,cy;
 doodle_pencil_pos(&cx,&cy);
 const float t=UI_DOODLE_PEN_TILE;
 if(S.editing) {   // drawing: the pencil is in use, a dark tile with the paper's pencil
  C2D_DrawRectSolid(cx-t,cy-t,UI_Z_TEXT,t*UI_LOOK_TWO,t*UI_LOOK_TWO,ink);
  pencil_shape(cx,cy,UI_DOODLE_PEN_SIZE,paper_col,theme_alpha(paper_col,UI_DOODLE_PEN_WOOD),ink,UI_Z_TEXT+UI_Z_STEP);
 } else {
  const u32 grey=theme_alpha(ink,UI_DOODLE_PEN_ALPHA);
  pencil_shape(cx,cy,UI_DOODLE_PEN_SIZE,grey,theme_alpha(ink,UI_DOODLE_PEN_WOOD*UI_DOODLE_PEN_ALPHA/UI_ALPHA_OPAQUE),paper_col,UI_Z_TEXT);
 }
}

// The tray: the shared bar's tabs (soft pencil, sharp pencil, eraser, undo Y, done B), the chosen tool raised. It is
// drawn over the page's own bar, so it goes in order, not by depth.
static PSX3D_COLD void tray_draw(int tool)
{
#ifdef __3DS__
 int dt=tool==TRAY_SHARP?R15_DOODLE_TOOL_FINE:tool==TRAY_ERASER?R15_DOODLE_TOOL_ERASER:R15_DOODLE_TOOL_SOFT;
 C2D_Flush();
 C3D_DepthTest(false,GPU_ALWAYS,GPU_WRITE_COLOR);
 r15_draw_doodle_screen(dt,state_p && S.d && !doodle_empty(S.d),state_p && S.has_ink,false);
 C2D_Flush();
 C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_ALL);
#else
 static const ui_button_t tabs[TRAY_TABS]={{UI_LOOK_ZERO,"Soft",UI_ICON_NONE,false},{UI_LOOK_ZERO,"Sharp",UI_ICON_NONE,false},
  {UI_LOOK_ZERO,"Eraser",UI_ICON_NONE,false},{KEY_Y,"Undo",UI_ICON_NONE,false},{KEY_B,"Done",UI_ICON_CHECK,false}};
 const theme_t *th=theme();
 C2D_Flush();
 C3D_DepthTest(false,GPU_ALWAYS,GPU_WRITE_ALL);
 /* the page's own bar is under it and the bar's strip lets the screen through: the screen first */
 C2D_DrawRectSolid(UI_LOOK_ZERO,BAR_TOP,UI_Z_BAND,UI_BOTTOM_SCREEN_WIDTH,UI_SCREEN_HEIGHT-BAR_TOP,th->surface);
 ui_tabs_icons(tabs,TRAY_TABS,tool);
 const float y=theme_is_room()?BAR_ICON_ALONE_Y:UI_LOOK_BAR_ICON_Y;
 for(int i=TRAY_SOFT;i<=TRAY_ERASER;i++) {
  const float x=UI_BOTTOM_SCREEN_WIDTH_F*(i+UI_LOOK_HALF)/TRAY_TABS;
  const u32 ink=theme_row(th,i==tool?UI_LOOK_ONE:UI_DOODLE_TRAY_DIM,UI_ALPHA_OPAQUE);
  if(i==TRAY_ERASER){eraser_shape(x,y,ink,UI_Z_TEXT);continue;}
  pencil_shape(x-UI_DOODLE_TOOL_NUDGE,y-UI_DOODLE_TOOL_NUDGE,UI_DOODLE_TOOL_SIZE,ink,theme_alpha(ink,UI_DOODLE_PEN_WOOD),ink,UI_Z_TEXT);
  C2D_DrawLine(x+UI_DOODLE_SAMPLE_X0,y+UI_DOODLE_SAMPLE_Y,ink,x+UI_DOODLE_SAMPLE_X1,y+UI_DOODLE_SAMPLE_Y,ink,
   i==TRAY_SOFT?UI_DOODLE_SAMPLE_SOFT:UI_DOODLE_SAMPLE_SHARP,UI_Z_TEXT);
 }
 const float ux=UI_BOTTOM_SCREEN_WIDTH_F*(TRAY_UNDO+UI_LOOK_HALF)/TRAY_TABS-UI_DOODLE_UNDO_NUDGE;
 undo_shape(ux,y,theme_row(th,UI_DOODLE_TRAY_DIM,UI_ALPHA_OPAQUE),UI_Z_TEXT);
 C2D_Flush();
 C3D_DepthTest(true,GPU_GEQUAL,GPU_WRITE_ALL);
#endif
}
