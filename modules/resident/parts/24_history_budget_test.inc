static DIR *budget_missing(const char *path) { (void)path; return NULL; }
static int budget_missing_error(void) { return ENOENT; }
static void test_part_history_budget(const bb_resident_exports *exp)
{
 const bb_budget_io io={.open_dir=budget_missing,.error=budget_missing_error};
 assert(exp->history_budget->entries(&io,NULL,0,NULL,NULL,false));
 unsigned long long bytes=17;
 assert(exp->history_budget->quick(&io,false,&bytes) && bytes==17);
 assert(!exp->history_budget->trim(&io,NULL,NULL,"missing",0,&bytes) && bytes==17);
}
