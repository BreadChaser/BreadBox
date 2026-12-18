void bb_settings_game(const bb_system_t *s,const char *path,const char *key,const char *title,void (*top)(void *),void *ud)
{
 assert(s && path && *path && key && *key && title && *title && top);
 if (close_in_system) {
  // Pull from game borrows the menu's memory, then Options draws its backdrop again.
  assert(view.rows && boxes);
  shelf_box *before = boxes;
  int selected = view.sel[view.row];
  float pulled = view.pull;
  for (int i=0; i<2; ++i) {
   shelf_release();
   assert(view.rows == rows && boxes == before && built);
   assert(view.sel[view.row] == selected && view.pull == pulled);
   top(ud);
  }
 }
 system_settings_run(s);
}
