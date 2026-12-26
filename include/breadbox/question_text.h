/* The words of the questions asked with ui_confirm_pick_n (a list on the card: the body, then one row per answer),
 * in one place: the GBA and libretro runners and the drawings use them, and tests/ui_fit/strings.py checks that
 * every title, answer and body fits the card (body rows + answer rows within its rows). */
#pragma once
#define Q_FOREIGN_TITLE "Save looks different"
/* with a backup (four answers), then without one (three answers) */
#define Q_FOREIGN_BODY "It may be from another emulator."
#define Q_FOREIGN_ALONE "It may be from another emulator. Use it, or start empty?"
#define Q_USE_IT "Use it"
#define Q_START_EMPTY "Start empty"
#define Q_RESTORE_BACKUP "Restore backup"
#define Q_BACK "Back"
#define Q_PROGRESS_TITLE "Which progress?"
/* the answers carry each copy's date and time at the row's right: "Current\t11/29 3:14 PM" (sys_gba.c legacy_date) */
#define Q_PROGRESS_BODY "Both stay on the SD card."
#define Q_WITH_VALUE "%s\t%s"
#define Q_CURRENT "Current"
#define Q_EARLIER "Earlier"
#define Q_WHOSE_TITLE "Whose save is this?"
#define Q_WHOSE_SHARED "%s and %s shared one save. The original stays on your SD card."
#define Q_WHOSE_ALONE "BreadBox couldn't tell which game this save is for. The original stays on your SD card."
#define Q_WITHOUT_TITLE "Play without save?"
#define Q_WITHOUT_BODY "BreadBox couldn't read your earlier save. It's still on your SD card."
#define Q_PLAY_WITHOUT "Play without it"
#define Q_GO_BACK "Go back"
#define Q_ERASE_PAGE_TITLE "Erase this drawing?"
#define Q_ERASE_ALL_TITLE "Erase every drawing?"
#define Q_ERASE "Erase"
#define Q_ERASE_ALL "Erase all"
#define Q_KEEP "Keep"
/* SD folders (placeholders until the owner approves the words; progress_cards.c). "Keep" never promises the older
 * copy is in Earlier saves: it stays where it is on the SD card. */
#define Q_COPIES_TITLE "Two copies of this game's saves"
#define Q_COPIES_BODY "An older BreadBox changed these saves. Switching replaces every slot; the current saves go to Earlier saves."
#define Q_COPIES_KEEP "Play current saves"
#define Q_COPIES_OLDER "Switch to older saves"
#define Q_FULL_TITLE "Not enough room to switch"
#define Q_FULL_BODY "Free some space on the SD card to choose. Your current saves play; nothing was changed."
#define Q_UNREADABLE_TITLE "Older saves couldn't be read"
#define Q_OTHER_SAVE_TITLE "Another save file found"
#define Q_OTHER_SAVE_BODY "This game's folder has a second save file. The game uses its own save; the other file is left as it is."
#define Q_OLD_SAVE_TAKEN_TITLE "Starting with a new save"
#define Q_OLD_SAVE_TAKEN_BODY "Another copy of this game already uses the save in the old folder. This one starts fresh; that save is left as it is."
#define Q_UNREADABLE_BODY "An older copy of this game's saves couldn't be read. Nothing was changed."
#define Q_SAVE_OWNER_UNKNOWN "BreadBox could not verify who owns these saves. Keep the files and restore the save folder from a backup of this game."
#define Q_PLAY "A  Play"
#define Q_HOLD_TITLE "This game's saves need a look"
#define Q_HOLD_BODY "A save change couldn't be checked. Nothing was lost. Put back an earlier copy to play."
#define Q_HOLD_NAME_USED_BODY "Another game's save folder is using this game's folder name. Nothing was lost. Put back an earlier copy to play; it gets its own folder."
#define Q_HOLD_RESTORE "A  Restore earlier copy"
#define Q_HOLD_BACK "B  Back"
#define Q_EARLIER_TITLE "Earlier saves"
#define Q_EARLIER_NONE "Nothing kept yet."
#define Q_EARLIER_FAILED "Earlier saves could not be opened or put back. Check the SD card."
#define Q_EARLIER_BUSY "Saves are still being checked. Try again in a moment."
#define BBP_EARLIER_CANCELLED (-5)   /* Back during the owner check, before the visit */
#define Q_EARLIER_FLAT "This game still uses its earlier saves. Save Slots are not available for it yet."
#define BBP_EARLIER_NO_SPACE (-7)   /* on-demand move ran out of space */
#define BBP_EARLIER_FLAT (-6)   /* no folder and still playing from the released files */
#define BBP_EARLIER_ABSENT (-4)   /* owner visit only, verified absent with no loose progress */
#define BBP_EARLIER_BUSY (-3)   /* bbp_earlier_saves: a move or the game's session holds its saves (shown Q_EARLIER_BUSY) */
static inline const char *bb_earlier_problem(int result)
{
	return result == BBP_EARLIER_FLAT ? Q_EARLIER_FLAT : result == BBP_EARLIER_BUSY ? Q_EARLIER_BUSY : Q_EARLIER_FAILED;
}
#define Q_PUT_BACK_TITLE "Put this save back?"
#define Q_PUT_BACK_BODY "Your save from now stays in Earlier saves."
#define Q_PUT_BACK_HOLD_BODY "Your newer copy is kept in Backups."
#define Q_PUT_BACK "A  Put back"
#define Q_CANCEL "B  Cancel"
