/* Record the wait drawn for this command before the first serialization
 * (Quick Load writes Undo first). Other saves need no wait here. */
static unsigned quick_expected,quick_drawn;
void ui_game_notice(const char *text,bool alert)
{
 assert(!alert && quick_expected && !quick_drawn);
 assert(!strcmp(text,quick_expected==2?"Saving...":"Loading..."));
 quick_drawn=quick_expected;
}
static void quick_writing(void)
{
 if(!quick_expected)return;
 assert(quick_drawn==quick_expected);
 quick_expected=quick_drawn=0;
}
