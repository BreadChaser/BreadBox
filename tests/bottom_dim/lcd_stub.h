#include <assert.h>
enum { BB_CONSOLE_MODEL_OLD2DS=3, BB_CONSOLE_MODEL_NEW2DS_XL=5, GSPLCD_SCREEN_BOTTOM=2 };
#define R_FAILED(rc) ((rc)<0)
extern bool sw_nolcd, refuse;
extern unsigned model, opens, closes, ons, offs, fail_wake;
static inline int CFGU_GetSystemModel(uint8_t *v) { *v=model; return 0; }
static inline int gspLcdInit(void) { if (refuse) return -2; opens++; return 0; }
static inline void gspLcdExit(void) { closes++; }
static inline int GSPLCD_PowerOnBacklight(int s) { assert(s==GSPLCD_SCREEN_BOTTOM); ons++; return fail_wake ? (--fail_wake,-1) : 0; }
static inline int GSPLCD_PowerOffBacklight(int s) { assert(s==GSPLCD_SCREEN_BOTTOM); offs++; return 0; }
