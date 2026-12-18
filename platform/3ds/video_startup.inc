/* Always start from black. Only a known first scan supplies a bottom notebook. */
__attribute__((__noinline__, section(".bb_menu.text.startup_present"))) void video_startup_present(void (*draw_bottom)(void *))
{
 if(!gspHasGpuRight() || !C3D_FrameBegin(0))return;
 C2D_TargetClear(top,C2D_Color32(0,0,0,255));
 top_begin(top);
 if(stereo_on){
  C2D_TargetClear(top_r,C2D_Color32(0,0,0,255));
  top_begin(top_r);
 }
 C2D_TargetClear(bottom,C2D_Color32(0,0,0,255));
 C2D_SceneBegin(bottom);
 if(draw_bottom)draw_bottom(NULL);
 C3D_FrameEnd(0);
 frame_end_tick=svcGetSystemTick();
 gspWaitForVBlank();
}
