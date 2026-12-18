/* Bounded SNES cheat lists at launch and pause. GPL-2.0-or-later. */
#include <string.h>
#include "bb_cheat_file.h"
#include "bb_snes_cheat_menu.h"
#include "bb_snes_cheats.h"
#include "cold_code.h"

BB_MENU_OBJECT;

bool bb_cheats_snes_valid(const char *code)
{
    bb_snes_cheat_part parts[BB_SNES_CHEAT_PARTS];
    return bb_snes_cheat_parse(code, parts) != 0;
}

static const char unsupported[] BB_MENU_CONST = "Code not supported";
static const char apply_failed[] BB_MENU_CONST = "Could not apply the change. Close the list and open it again.";

static bool copy_code(const char *bytes, size_t size, char code[BB_SNES_CHEAT_BYTES + 1])
{
    if (!size || size > BB_SNES_CHEAT_BYTES || memchr(bytes, 0, size))
        return false;
    memcpy(code, bytes, size);
    code[size] = 0;
    return bb_cheats_snes_valid(code);
}

static bool read_code(bb_cheats *view, unsigned row, bool *on)
{
    char code[BB_SNES_CHEAT_BYTES + 1];
    size_t size;
    const char *bytes = bb_cheat_file_code(view, row, &size, on);
    return bytes && copy_code(bytes, size, code);
}

/* Use the same order in the paused list and in the core. A waiting entry
 * takes over when a slot is freed. */
static int apply_or_find(bb_cheats *view, unsigned target, bool by_row, bool apply)
{
    int rows = bb_cheat_file_rows(view);
    if (rows < 0)
        return -1;

    char code[BB_SNES_CHEAT_BYTES + 1];
    unsigned slot = 0;
    if (apply)
        view->reset();
    for (unsigned row = 0; row < (unsigned)rows && slot < BB_SNES_CHEATS_ON; ++row) {
        if (by_row && row > target)
            break;
        bool on;
        size_t size;
        const char *bytes = bb_cheat_file_code(view, row, &size, &on);
        if (!bytes || !on || !copy_code(bytes, size, code))
            continue;
        if (apply)
            view->set(slot, true, code);
        else if ((by_row ? row : slot) == target)
            return 0;
        ++slot;
    }
    return apply ? 0 : -1;
}

void bb_cheats_open_snes(bb_cheats *view, const char *system, const char *key,
                        void (*reset)(void), void (*set)(unsigned, bool, const char *))
{
    bb_cheats_close(view);
    view->reset = reset;
    view->set = set;
    view->valid = bb_cheats_snes_valid;
    reset();
    if (bb_cheat_file_open(view, system, key))
        apply_or_find(view, 0, false, true);
    bb_cheats_leave(view);
}

bool bb_cheats_snes_enabled(bb_cheats *view, unsigned row)
{
    return apply_or_find(view, row, true, false) >= 0;
}

const char *bb_cheats_snes_note(bb_cheats *view, unsigned row)
{
    int rows = bb_cheat_file_rows(view);
    if (rows < 0 || row >= (unsigned)rows)
        return NULL;
    bool on;
    if (!read_code(view, row, &on))
        return unsupported;
    return on && !bb_cheats_snes_enabled(view, row) ? bb_cheat_file_limit_message() : NULL;
}

bool bb_cheats_snes_toggle(bb_cheats *view, unsigned row)
{
    view->refused = NULL;
    bool on;
    if (!read_code(view, row, &on)) {
        view->refused = unsupported;
        return false;
    }
    bool blocked = on ? !bb_cheats_snes_enabled(view, row)
                      : apply_or_find(view, BB_SNES_CHEATS_ON - 1, false, false) >= 0;
    if (blocked) {
        view->refused = bb_cheat_file_limit_message();
        return false;
    }
    if (!bb_cheat_file_enable(view, row, !on))
        return false;
    if (apply_or_find(view, 0, false, true) < 0 &&
        apply_or_find(view, 0, false, true) < 0) {
        view->refused = apply_failed;
        return false;
    }
    return true;
}
