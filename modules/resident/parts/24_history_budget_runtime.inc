extern bool mod_history_quick(const bb_budget_io *,bool,unsigned long long *);
extern bool mod_history_trim(const bb_budget_io *,const char *,const char *,const char *,time_t,unsigned long long *);
extern bool mod_history_entries(const bb_budget_io *,hist_entry_t *,int,const char *,const char *,bool);
static const bb_budget_api history_budget_api={.quick=mod_history_quick,.trim=mod_history_trim,.entries=mod_history_entries};
