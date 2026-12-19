#include "ui_trace_views.h"
// Shared theme picker for Settings > Customize.
#include <stddef.h>
#include "theme.h"
#ifdef __3DS__
#include "r15_screens.h"
#include "theme_assets.h"
#endif
#include "ui_style.h"
#include "ui_list.h"
#include "ui_pause.h"
#include "ui.h"
#include "scene.h"
#include "cold_code.h"
static const char *name(int i, void *ud) { (void)ud; return theme_get(i)->name; }
#ifdef __3DS__
bool theme_picker_has_preview(void) { C2D_Image img; return theme_assets_image(BB_THEME_TEX_PREVIEW, &img); }
#endif

#include "components/theme_picker.inc"
