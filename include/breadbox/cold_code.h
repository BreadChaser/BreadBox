// The cold-code section for saves, menus and messages (core-first.ld)
#pragma once

// Code that runs only for saves, menus and messages: linked after all other
// frontend code (core-first.ld), so it never moves the per-frame code.
#define PSX3D_COLD __attribute__((noinline, section(".psx3d_cold.text")))

// New cold code that must not move the measured pins inside the cold code (the atlas helper, core-first.ld): it
// links after them, as new files link last.
#define BB_LATE_COLD __attribute__((noinline, section(".bb_late_cold.text")))

// New data that must not move any existing object: zeroed variables and constants placed after all others
// (core-first.ld .bb_late_bss and .rodata.whatsnew), so every trunk object keeps its address, page offset and
// cache-line alignment. Late zeroed state has only the rest of the image's last page (about 3 KiB; every link
// prints it as late_bss): larger buffers belong on the heap.
#define BB_LATE_BSS __attribute__((section(".bb_late.bss")))
#define BB_LATE_CONST __attribute__((section(".bb_late.const")))

// Zeroed state that exists only while a loadable core's session holds the executable arena (core.mk
// <id>_CORE_SESSION_STATE_KIB): it lives at the end of that core's arena slot (system-linker.py), every claim zeroes it,
// and it takes no room of the image. Never touch it outside such a session: other systems use that memory then.
#define BB_SESSION_BSS __attribute__((section(".bb_session.bss")))

// New cold functions and their data fit in existing alignment gaps on 3DS. Unmarked growth only has the
// little room left in its fixed layout window (docs/building.md); the link names what to mark when it is full.
// Apply these to definitions. Each input gets a section of its own.
#define BB_MENU_STRING_(n) #n
#define BB_MENU_STRING(n) BB_MENU_STRING_(n)
#define BB_MENU_SECTION(kind) section(".bb_menu." kind "." BB_MENU_STRING(__COUNTER__))
#define BB_MENU_CODE __attribute__((noinline, BB_MENU_SECTION("text")))
#define BB_MENU_CONST __attribute__((BB_MENU_SECTION("rodata")))
// Read-only tables packed with the menu code: the code gaps have room to spare, the constants gaps are short.
#define BB_MENU_TEXT_CONST __attribute__((BB_MENU_SECTION("text")))
#define BB_MENU_DATA __attribute__((BB_MENU_SECTION("data")))
// A whole file of menu code, written once at file scope (BB_MENU_OBJECT;): its functions, constants and string
// literals, and initialized variables go to the alignment gaps, its zeroed variables after everything pinned
// (tools/build/menu-layout.py). No per-definition marks needed. Not for files the linker script places by name.
#define BB_MENU_OBJECT __asm__(".pushsection .bb_menu_object,\"\",%progbits\n.popsection")
// As BB_MENU_OBJECT, with its read-only constants and strings in the code gaps.
#define BB_MENU_OBJECT_TEXT_CONST __asm__(".pushsection .bb_menu_object_text_const,\"\",%progbits\n.popsection")

// With BB_MENU_OBJECT, pack only the object's string literals with its code.
#define BB_MENU_TEXT_STRINGS __asm__(".pushsection .bb_menu_text_strings,\"\",%progbits\n.popsection")
