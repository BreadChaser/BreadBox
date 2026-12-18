#pragma once
#include "history.h"
#include <dirent.h>
#include <sys/stat.h>
/* The worker retains its checkpoint and fault-tracing callbacks. The
 * resident module owns no directory handles or session storage between calls. */
typedef bool (*bb_budget_entry)(const char *name,bool is_dir,unsigned long long size,void *ctx);
typedef struct {
 DIR *(*open_dir)(const char *);
 struct dirent *(*next)(DIR *,const char *);
 int (*close_dir)(DIR *,const char *);
 int (*info)(const char *,struct stat *);
 int (*error)(void);
 bool (*join)(char *,size_t,const char *,const char *);
 bool (*permit)(void);
 bool (*removed)(const char *,const char *);
 bool (*marker)(const char *,char *);
 hist_entry_t *(*scan)(const char *,int *,bool *,bool *,bool *);
 bool (*discard)(const hist_entry_t *,bool);
 int (*list_dir)(const char *path,bb_budget_entry visit,void *ctx);
} bb_budget_io;
typedef struct {
 bool (*quick)(const bb_budget_io *,bool,unsigned long long *);
 bool (*trim)(const bb_budget_io *,const char *,const char *,const char *,time_t,unsigned long long *);
 bool (*entries)(const bb_budget_io *,hist_entry_t *,int,const char *,const char *,bool);
} bb_budget_api;
