/* BreadBox: included first in every C++ object of the core (Makefile). The C++ library's templates the core uses
 * (std::string above all) are compiled into the core itself instead of being taken from the library's prebuilt copies,
 * so every allocation they make is the core's own and goes to its session arena (tools/build/core_memory.py checks that
 * no library function is left; systems/gb/gb_mem.h). */
#ifndef BB_GB_SESSION_PRELUDE_H
#define BB_GB_SESSION_PRELUDE_H
#ifdef __cplusplus
#include <bits/c++config.h>
#undef _GLIBCXX_EXTERN_TEMPLATE
#define _GLIBCXX_EXTERN_TEMPLATE 0
#endif
#endif
