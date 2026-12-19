#ifndef PSX3D_DEVNET_H
#define PSX3D_DEVNET_H
#include "devtools.h"
#include <3ds.h>
#define DEV_COMMAND_MAX 16384
#define DEV_HISTORY 60
#define DEV_METRICS 88
/* Numeric JSON/TSV columns, kept in one order for live and batch output. */
extern const char *const dev_columns[DEV_METRICS];
typedef struct {
	u64 seq, ms;
	double v[DEV_METRICS];
	char audio[256], pica[1024], probe[512];
} dev_measurement;
#if BB_DEV_REMOTE
void devnet_init(void);
void devnet_notification_done(void);
bool devnet_stopping(void);
/* Terminal exit only. Request socket retirement and wait briefly without tearing down SOC. */
void devnet_retire_listener(void);
bool devnet_exit_timeout(uint64_t timeout); /* failed join retains resources */
void devnet_exit(void);
bool devnet_take(char *command);
void devnet_reply(const char *json);
void devnet_status(const char *json);
void devnet_sample(const dev_measurement *s, bool reset);
bool devnet_shot(const char *path, bool bottom);
bool devnet_shot_eyes(const char *path);   /* top screen: left eye above, right eye below */ /* main copies only; worker encodes */
bool devnet_import_active(void);
void devnet_import_reply(const char *path, const char *sha256);
void devnet_start_update(const char *args);
void devnet_update_reply(const char *args); /* after current game fully unloaded */
void devnet_busy(bool busy); /* game or batch running: file commands wait */
#else
static inline void devnet_init(void) {}
static inline void devnet_notification_done(void) {}
static inline bool devnet_stopping(void) { return false; }
static inline void devnet_retire_listener(void) {}
static inline bool devnet_exit_timeout(uint64_t timeout) { (void)timeout; return true; }
static inline void devnet_exit(void) {}
static inline bool devnet_take(char *command) { (void)command; return false; }
static inline void devnet_reply(const char *json) { (void)json; }
static inline void devnet_status(const char *json) { (void)json; }
static inline void devnet_sample(const dev_measurement *s, bool reset) { (void)s; (void)reset; }
static inline bool devnet_shot(const char *path, bool bottom) { (void)path; (void)bottom; return false; }
static inline bool devnet_shot_eyes(const char *path) { (void)path; return false; }
static inline bool devnet_import_active(void) { return false; }
static inline void devnet_import_reply(const char *path, const char *sha256) { (void)path; (void)sha256; }
static inline void devnet_start_update(const char *args) { (void)args; }
static inline void devnet_update_reply(const char *args) { (void)args; }
static inline void devnet_busy(bool busy) { (void)busy; }
#endif
#endif
