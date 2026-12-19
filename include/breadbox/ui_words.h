#ifndef UI_WORDS_H
#define UI_WORDS_H
/* The words every system says the same way. Defines only (no includes, no code): the PS1 frame file
 * (systems/ps1/emu.c) includes it without changing a byte of its pinned code. */
#define UI_SETTINGS_UNAVAILABLE "Settings unavailable"
#define UI_IMPORT_CHECK "Checking cartridge"
#define UI_IMPORT_SCAN "Looking for saves..."
#define UI_IMPORT_CANCEL "B to cancel"
#define UI_IMPORT_DETAILS "%s · %s"
#define UI_IMPORT_FOLDER "Folder"
#define UI_IMPORT_NO_DATE "No date"
#define UI_IMPORT_TITLE "Import save"
#define UI_IMPORT_FOUND "Found saves"
#define UI_IMPORT_NONE "No saves found. Put one in /3ds/BreadBox/Saves/Import or browse your SD card."
#define UI_IMPORT_START "Start this game once, then import your save here."
#define UI_IMPORT_MOVE_TITLE "Move this game's saves now?"
#define UI_IMPORT_MOVE_BODY "This game still uses its 0.9.5 saves. Move a verified copy into Save Slots now?\n\n"
#define UI_IMPORT_MOVE_YES "Move this game's saves now"
#define UI_IMPORT_MOVE_FAILED "Could not move this game's saves. Your original saves are unchanged."
#define UI_IMPORT_RETRY "Try again"
#define UI_HOME_TITLE "Home"
#define UI_ROOM_TITLE "Room"
#define UI_SETTINGS_UNAVAILABLE "Settings unavailable"
#define UI_CHECK_SD_RETRY "Check the SD card. Retry"
#define UI_CARD_COPY_UNREADABLE "This copy could not be read"
#define UI_CONTINUE_NOT_SAVED "Continue not saved"
#define UI_BACKUPS_UNAVAILABLE "Backups unavailable"
#define UI_UNAVAILABLE "Unavailable"
#define UI_NEW_3DS_REQUIRED "New 3DS required"
/* A saved moment is a postcard everywhere; a slot is only its
 * number. In-game saves stay "memory card" (PS1) and "game save" (GBA). Every system says these the same. */
#define UI_PC_NAME "Postcard %d"   /* the title of a postcard place on the board's top screen, every system */
#define UI_PC_NAME_BIG "No. %d"   /* the big card's handwriting has 76 px: "Postcard 12" is 93 px there, so the number alone, the same on every system */
#define UI_PC_NAME_NEW UI_PC_NAME "  -  new save"
#define UI_PC_SAVED "Postcard %d saved"
#define UI_PC_SAVED_OVER "Postcard %d saved. The old one is in the backups"
#define UI_PC_LOADED "Postcard %d loaded"
#define UI_PC_SAVE_FAILED "Could not save the postcard. Check the SD card."
/* Same moment, same sentence on every system (the PS1 frame file keeps its own literals for the first three) */
#define UI_REWIND_NO_MEMORY "Rewind unavailable: not enough memory"
#define UI_REWIND_RESTARTED "Rewind failed: the game was restarted"
#define UI_REWIND_GOES_ON "Rewind failed: the game goes on from here"
#define UI_REWIND_RESTART_TO_CONTINUE "Rewind failed. Restart the game to continue."
#define UI_GAME_RESET_DONE "Game reset. Undo it in the menu"
#define UI_NOT_SAVED "Not saved. Check the SD card."   /* a battery save, settings file or memory card write failed */
#define UI_PC_LOAD_FAILED "Could not load the postcard."
#define UI_PC_START_FAILED "Could not start the game\n" UI_PC_LOAD_FAILED
#define UI_PC_DELETE_TITLE "Couldn't delete the postcard."
#define UI_PC_RESTORE_TITLE "Couldn't restore the postcard."
#define UI_PC_CHECK_SD "Check the SD card."
#define UI_PC_DELETE_FAILED UI_PC_DELETE_TITLE " " UI_PC_CHECK_SD
#define UI_PC_RESTORE_FAILED UI_PC_RESTORE_TITLE " " UI_PC_CHECK_SD
#define UI_PC_ALL_USED "All 12 postcards are used. Pick one to replace."
#define UI_PC_EMPTY_BOARD "Nothing saved yet."
#define UI_PC_NOTHING_SAVED "Nothing saved yet. Press X to save a postcard."
/* The Continue question (the shared pause component): its words when Start over could not move the old spot */
#define UI_CONTINUE_OVER_FAILED "Could not start over: your spot is kept. Check the SD card."   /* the postcard's red foot, two lines */
#define UI_CONTINUE_BIOS_NOTE "Start over to use your BIOS choice."
#define UI_CONTINUE_BIOS_MISSING "Chosen BIOS unavailable. Start over uses Built-in."
#define UI_CONTINUE_LOAD_FAILED "Could not load Continue. Your Continue point and saves are kept."
#endif
