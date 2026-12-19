// Host tests that supply their own cold-code declarations use no menu sections.
#ifndef BB_FRAME_SPEED
#define BB_FRAME_SPEED
#endif
#define PSX3D_COLD
#define BB_MENU_CODE
#define BB_COLD_SIZE
#define BB_FRAME_SPEED
#define BB_MENU_CONST
#define BB_MENU_TEXT_CONST
#define BB_MENU_DATA
#define BB_LATE_BSS
#define BB_MENU_BSS
#define BB_MENU_OBJECT extern int bb_menu_object_host_stub
#define BB_MENU_OBJECT_TEXT_CONST extern int bb_menu_object_text_const_host_stub
#define BB_MENU_TAIL_CODE
#define BB_MENU_TAIL_CONST
#define BB_MENU_TAIL_OBJECT extern int bb_menu_tail_object_host_stub
#define BB_MENU_TEXT_STRINGS extern int bb_menu_text_strings_host_stub
#define BB_MENU_OBJECT_TEXT_CONST extern int bb_menu_object_text_const_host_stub
