#ifndef BB_PROGRESS_BUILD_H
#define BB_PROGRESS_BUILD_H

/* The path probe links the resident code without any game-folder discovery
 * or publication callers. It continues to launch games on the released paths. */
#if (defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS) || \
    (defined(BB_PROGRESS_PATHS_PROBE) && BB_PROGRESS_PATHS_PROBE)
#define BB_PROGRESS_PATHS 1
#else
#define BB_PROGRESS_PATHS 0
#endif

/* PlayStation games move into their per-game folders with every other system. BB_PS1_FOLDERS_OFF (A/B and
 * tests only, never a player build) keeps PlayStation on the 0.9.5 layout in a folder build. */
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS && !defined(BB_PS1_FOLDERS_OFF)
#define BB_PS1_FOLDERS 1
#else
#define BB_PS1_FOLDERS 0
#endif

#endif
