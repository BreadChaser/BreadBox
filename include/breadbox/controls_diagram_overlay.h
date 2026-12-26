#pragma once
/* The Controls screen overlay (overlays/controls_diagram): the import table the app supplies and the one request.
 * The overlay draws the picture and runs the input flow; the app owns the frame, the input and the control models. */
#include <stdbool.h>
#include <stdint.h>
#include "control_view.h"
#include "controls_services.h"
#include "menu_overlay.h"
#include "r15_chrome.h"
#include "ui_play_controls.h"
#include "ui_button.h"

typedef struct {
 bool mirror,flat,running,rewind,hand_drawn;
 int cartridge_fps;
 bool (*offered)(int,int,bool);
 void (*panel)(const r15_play_panel *,r15_play_panel_geo *);
 void (*geometry)(ui_play_layout *);
} cd_panel_style;

enum { BB_CONTROLS_DIAGRAM_ABI = 6 };

typedef enum { CD_NAV_BODY, CD_NAV_TOP, CD_NAV_PICKER, CD_NAV_HOTKEYS } cd_navigation;

/* the look's colors (Room, PSX3D, Simple and every theme share these roles) */
typedef struct { uint32_t ink, soft, paper, line, dim, body, screen, well, rim; } cd_palette;

/* Text flags passed directly through the body font import. */
enum { CD_TEXT_CENTER=8, CD_TEXT_RIGHT=4 };
enum { CD_ALIGN_LEFT, CD_ALIGN_CENTER, CD_ALIGN_RIGHT, CD_ALIGN_MASK=3, CD_ALIGN_LARGE=4, CD_FONT_SHIFT=8 };
enum { CD_SFX_MOVE, CD_SFX_VALUE, CD_SFX_ERROR };

/* libctru key bits, as the frame returns them */
enum { CD_KEY_A = 1u << 0, CD_KEY_B = 1u << 1, CD_KEY_SELECT = 1u << 2, CD_KEY_START = 1u << 3, CD_KEY_RIGHT = 1u << 4,
 CD_KEY_LEFT = 1u << 5, CD_KEY_UP = 1u << 6, CD_KEY_DOWN = 1u << 7, CD_KEY_R = 1u << 8, CD_KEY_L = 1u << 9,
 CD_KEY_X = 1u << 10, CD_KEY_Y = 1u << 11, CD_KEY_ZL = 1u << 14, CD_KEY_ZR = 1u << 15, CD_KEY_TOUCH = 1u << 20, CD_KEY_DRAG = 1u << 21,
 CD_KEY_CPAD_RIGHT = 1u << 28, CD_KEY_CPAD_LEFT = 1u << 29, CD_KEY_CPAD_UP = 1u << 30, CD_KEY_CPAD_DOWN = 1u << 31 };

#ifdef __arm__
#include <c3d/types.h>
typedef C3D_Mtx cd_matrix;
#else
typedef struct { float m[16]; } cd_matrix;
#endif
typedef struct {
 void (*save)(cd_matrix *);
 void (*restore)(const cd_matrix *);
 void (*translate)(float,float);
 void (*scale)(float,float);
 bool (*room)(void);
 void (*icon)(int,float,float,float,uint32_t,uint32_t);
 int save_icon,load_icon;
 void (*highlight)(const bb_theme_pack *,const r15_rect *,float);
} cd_ink;

typedef struct {
 bool (*apt_loop)(void);
 /* One frame: the page with its side bar and title, then draw(ud). Returns the keys that went down and the touch point. */
 uint32_t (*frame)(const char *title, const char *scope, const char *notice, const ui_button_t *bar, int nbar,cd_navigation nav,
                   void (*draw)(void *), void *ud, int *tx, int *ty);
 const bb_theme_pack *(*theme)(void);
 bool (*origin)(int *dx,cd_panel_style *);            /* screen offset and touch entry */
 bool (*confirm_reset)(const char *title, const char *body, bool game);   /* the app's reset question */
 void (*sfx)(int event);                      /* 0 move, 1 value, 2 error */
 /* drawing, valid inside draw(); the overlay builds its shapes from these */
 void (*rect)(int x, int y, int w, int h, uint32_t color);
 void (*line)(int x0, int y0, int x1, int y1, uint32_t color, int thick);
 void (*dot)(int cx, int cy, int radius, uint32_t color);
 void (*text)(float,float,float,uint32_t,uint32_t,const char *);
 float (*width)(float,const char *);
 float (*baseline)(int face);
 bool (*symbol)(int id,float x,float y,float size,uint32_t color);           /* a joypad id drawn with the app's glyphs */
 void (*mark)(float,float,float,int,float,float,float);
 const cd_ink *ink;
 const bb_theme_colors *(*popup)(const r15_rect *card);   /* NULL ends the popup layer */
} bb_controls_diagram_platform;
#define BB_CONTROLS_DIAGRAM_IMPORT_BYTES (16 * sizeof(void *))
#ifdef __arm__
_Static_assert(sizeof(bb_controls_diagram_platform) == 64u, "ARM32 controls overlay import table size");
#endif

enum { BB_CD_CLOSED = 0, BB_CD_QUIT = 1 };   /* QUIT: the app is closing (apt loop ended) */

extern const bb_controls_diagram_platform bb_controls_diagram_platform_3ds;
unsigned bb_controls_diagram_entry(const bb_overlay_imports *imports, void *arg);
