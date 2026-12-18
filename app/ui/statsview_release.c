/* The FPS overlay's text buffer can split the free heap if it survives a
 * game. Release it at launch, outside the pinned overlay frame code. */
#include <citro2d.h>
#include "statsview.h"
#include "cold_code.h"

extern C2D_TextBuf statsview_release_buffer;

BB_MENU_CODE void statsview_release(void)
{
	if (statsview_release_buffer)
		C2D_TextBufDelete(statsview_release_buffer);
	statsview_release_buffer = NULL;
}
