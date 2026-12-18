static BB_MENU_CODE void storage_bottom(void *unused)
{
 (void)unused;
#ifdef __3DS__
 const char *const messages[]={"Checking SD card.","Checking SD card..","Checking SD card..."};
 /* The first frames come before the notebook's screens are bound (startup_storage binds them on its thread): the
  * bottom screen stays clear until then, and is never drawn in a layout of its own. */
 if(bb_r15_ui_ready())r15_draw_progress_screen("Setup",messages[(osGetTime()/400)%3],-1,false);
#endif
}
