#pragma once
#include "control_actions.h"
#include "cold_code.h"
#include <string.h>

static inline bool control_physical_valid(int id)
{
 return (id>=-1 && id<=20) || cv_turbo(id) || cv_state(id) || id==CV_PAUSE;
}

bool control_record_valid(const char *key,const char *text);

/* Synchronous only. The app owns the file, writer and active bindings.
 * The overlay stages edits against private records, never against live kv. */
enum { CONTROL_STICK=16, CONTROL_SINGLES, CONTROL_FIELDS };
typedef struct { char key[32],value[64]; } control_record;
typedef struct {
 unsigned slots,singles,restore;
 int stick_base;
 int next[CONTROL_FIELDS];
 const int *actions;
 const char *key[CONTROL_FIELDS];
 int (*raw)(int);
 int (*factory)(int);
 const int *defaults;
} control_edit;
typedef bool (*control_stage)(control_edit *,control_record *,int *count,int capacity);
/* Callbacks and borrowed configuration state for the synchronous editor.
 * No pointer to an overlay object survives the return to the menu. */
typedef struct {
 const bool *in_game;
 const int *defaults,*stick_base;
 int *stick;
 unsigned *singles,*restore;
 const int **pending;
 int (*raw)(int),(*factory)(int),(*get)(const char *,int);
 void (*set)(int,int),(*forget)(const char *),(*settle)(void);
 bool (*save)(void),(*commit)(control_edit *,control_stage);
 void (*reopen)(const char *);
 const char *(*game_key)(void);
} control_writer;
typedef bool (*control_transaction)(const control_writer *,unsigned,const int *,unsigned);
bool cd_commit_maps(const control_writer *,unsigned,const int *,unsigned);
bool config_commit_maps(unsigned slots,const int *actions,unsigned singles,control_transaction stage);
bool gamecfg_commit_maps(control_edit *edit,control_stage stage);
