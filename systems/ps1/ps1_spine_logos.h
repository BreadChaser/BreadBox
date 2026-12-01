/* PlayStation game logos on jewel case spines. Off: on a jewel case's narrow spine a wide logo is an unreadable
 * speck, so the spine keeps the full title (owner's look, 2026-11-30). 1 brings the logos back (sys_ps1.c).
 * Host tests read this value (tests/shelf/spine_finish.c, tests/app/covers/lanes.c). */
#ifndef PS1_SPINE_LOGOS_H
#define PS1_SPINE_LOGOS_H
#ifndef PS1_SPINE_LOGOS   /* a diagnostic build may pass -DPS1_SPINE_LOGOS=1 */
#define PS1_SPINE_LOGOS 0
#endif
#endif
