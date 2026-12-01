// Host tests that supply their own cold-code declarations use no menu sections.
#define BB_MENU_CODE
#define BB_MENU_CONST
#define BB_MENU_DATA
#define BB_LATE_BSS
#define BB_MENU_OBJECT extern int bb_menu_object_host_stub
