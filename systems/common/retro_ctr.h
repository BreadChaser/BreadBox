#ifndef BB_RETRO_CTR_H
#define BB_RETRO_CTR_H
#include "retro_host.h"
bb_run_result bb_retro_ctr_run(const bb_launch *,const bb_retro_desc *,char *,size_t);
#ifdef BB_RETRO_CONTENT_BUFFER
/* Uses the library path for UI and progress, then frees the supplied cartridge buffer. */
bb_run_result bb_retro_ctr_run_buffered(const bb_launch *, const bb_retro_desc *, char *, size_t, void *, size_t);
#endif
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
/* Cold routing arguments for the shared runner. The registered core
 * descriptor and the GBA's initialized data keep their existing size. */
typedef struct {
 const char *folder, *owner_key;
 bool (*resolve)(const bb_launch *,const char *listed_key,char *,size_t);
} bb_retro_progress;
bb_run_result bb_retro_ctr_run_progress(const bb_launch *,const bb_retro_desc *,const bb_retro_progress *,
 char *,size_t,void *,size_t);
#endif
extern const bb_cheat_ops bb_retro_ctr_cheats;
/* The bundled cheat list (bb_cheatdb.h) the next run looks the cartridge up in, by the CRC-32 of its bytes; NULL: none. */
void bb_retro_ctr_cheat_db(const char *path);
extern const bb_save_ops bb_retro_ctr_save_ops;
bool bb_retro_ctr_state(int,bool);
bool bb_retro_ctr_key(const char *,unsigned);
/* Optional eye pictures from a system adapter (right: the right eye, else the left). The normal texture remains the
 * flat picture that saves, postcards, Continue, rewind and the pause card use. */
typedef struct {
 void (*disarm)(void);
 void (*prepare)(bool normal, bool screen);
 bool (*upload)(unsigned w, unsigned h, unsigned tw, unsigned th, bool filter);
 void *(*texture)(bool right);
 void (*measure)(uint64_t cost, uint64_t unshown_cost, bool shown, bool layered);
 void (*pause)(bool paused);
 void (*report)(void);
 void (*release)(void);
} bb_retro_stereo_ops;
void bb_retro_ctr_stereo(const bb_retro_stereo_ops *);
bool bb_retro_ctr_frame_skipped(void);
#ifdef BB_RETRO_SPEED
#include "retro_rewind_host.h"
/* What the runner adds to play for a system (retro_speed.c, retro_rewind.c). Set before bb_retro_ctr_run; the keys are the
 * app's FF / Rewind hotkey pairs. rewind_bytes: the history's one block, made once at game start (0: no rewind). */
typedef struct {
 bool fast_forward;
 uint8_t fps_row;   /* optional counter setting after the three common rows, zero if absent */
 size_t rewind_bytes;
} bb_retro_speed;
void bb_retro_ctr_speed(const bb_retro_speed *);
int bb_retro_ctr_rewind_state(void);
bool bb_retro_ctr_finish_failed_rewind(void);
#endif
#endif
