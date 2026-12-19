#include <string.h>
#include "cold_code.h"

#define SAMPLE_DETAIL " shown=%u skip=%u emu_ms=%.3f present_ms=%.3f max_emu_ms=%.3f audio_frames=%llu nonzero=%llu hash=%08lx; %s\n"
#define TOTAL_DETAIL " skipped=%u clock_rebases=%u paused_ms=%.3f wall_ms=%.3f\n"

/* Keep the format literals in the pinned runner intact. At the log sink,
 * identify its two loop-rate records before formatting the original args. */
BB_MENU_CODE const char *bb_log_rate_format(const char *format)
{
	static const char sample[] BB_MENU_CONST = "gba: frames=%u fps=%.2f speed=%.2f%%" SAMPLE_DETAIL;
	static const char total[] BB_MENU_CONST = "gba: elapsed_ms=%.3f speed=%.3f%%" TOTAL_DETAIL;
	static const char sample_loop[] BB_MENU_CONST =
		"gba: frames=%u loop_fps=%.2f loop_speed=%.2f%%" SAMPLE_DETAIL;
	static const char total_loop[] BB_MENU_CONST =
		"gba: elapsed_ms=%.3f loop_speed=%.3f%%" TOTAL_DETAIL;
	if (!strcmp(format, sample))
		return sample_loop;
	if (!strcmp(format, total))
		return total_loop;
	return format;
}
