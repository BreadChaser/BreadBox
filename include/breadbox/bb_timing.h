/* Measurement builds only (EXTRA_DEFS=-DBB_MOVE_TIMING=1): a log line at each step of a launch's save work, so the
 * steps' times can be read from the log's timestamps. Every other build compiles these out. */
#pragma once
#if defined(BB_MOVE_TIMING) && BB_MOVE_TIMING
#ifndef log_printf   /* the folder module's import shim names it already */
void log_printf(const char *fmt, ...);
#endif
#define BB_TIMING(...) log_printf("timing: " __VA_ARGS__)
#else
#define BB_TIMING(...) ((void)0)
#endif
