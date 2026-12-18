/* Boot binding for the synchronous storage bodies in app/services and systems/gba. */
#include "bb_folders_api.h"

const bb_folder_imports *mod_folder_io;

/* As in folders_bridge.c, check each pointer by offset. This avoids emitting
 * a separate load and branch for every import on the 3DS. */
_Static_assert(sizeof(bb_folder_imports) <= UINT16_MAX, "folder import offsets");
#define BB_FOLDER_IMPORT(name) _Static_assert(sizeof(((bb_folder_imports *)0)->name) == sizeof(uintptr_t), "import pointer size");
#include "bb_folders_imports.inc"
#undef BB_FOLDER_IMPORT
static const uint16_t import_offsets[] = {
#define BB_FOLDER_IMPORT(name) offsetof(bb_folder_imports, name),
#include "bb_folders_imports.inc"
#undef BB_FOLDER_IMPORT
};

static bool bind_folders(const bb_folder_imports *io)
{
    if (!io || !io->error || !io->systems || !io->system_count || !io->special_state_names)
        return false;
#if BB_PS1_FOLDERS
    if (!io->saveid_provisional_ref || !io->saveid_unreadable_ref)
        return false;
#endif
    for (size_t i = 0; i < sizeof import_offsets / sizeof import_offsets[0]; ++i) {
        uintptr_t address;
        __builtin_memcpy(&address, (const uint8_t *)io + import_offsets[i], sizeof address);
        if (!address) return false;
    }
    mod_folder_io = io;
    return true;
}

const bb_folder_exports resident_folder_exports = {
    .bind = bind_folders,
#define BB_FOLDER_VALUE(ret, name, params, args) .name = name,
#define BB_FOLDER_VOID BB_FOLDER_VALUE
#include "bb_folders_exports.inc"
#undef BB_FOLDER_VOID
#undef BB_FOLDER_VALUE
};
