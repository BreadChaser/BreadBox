#pragma once
/* The active controller can supply the latest Undo to the shared Pause
 * panel. A native replacement or either session boundary retires it. */
extern void (*bb_session_undo)(void);
