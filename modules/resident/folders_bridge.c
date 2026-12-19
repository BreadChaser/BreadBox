/* App trampolines and storage services for the boot-loaded folder code. */
#if defined(__3DS__) && defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#include "bb_folders_api.h"
#include "cold_code.h"
#include "resident_module.h"

BB_MENU_OBJECT_TEXT_CONST;

static int *app_errno(void) { return &errno; }

static const bb_folder_imports folder_imports = {
    .error = app_errno,
    .systems = bb_systems,
    .system_count = &bb_system_count,
    .special_state_names = bbp_special_state_names,
#if BB_PS1_FOLDERS
    .saveid_provisional_ref = &saveid_provisional,
    .saveid_unreadable_ref = &saveid_unreadable,
#endif
#define BB_FOLDER_IMPORT(name) .name = name,
#include "bb_folders_imports.inc"
#undef BB_FOLDER_IMPORT
};

static const bb_folder_exports *folders BB_MENU_DATA = (const bb_folder_exports *)(uintptr_t)1;

_Static_assert(sizeof(bb_folder_exports) <= UINT16_MAX, "folder export offsets");
_Static_assert(sizeof(((bb_folder_exports *)0)->bind) == sizeof(uintptr_t), "ARM function pointer size");

static const uint16_t export_offsets[] = {
    offsetof(bb_folder_exports, bind),
#define BB_FOLDER_VALUE(ret, name, params, args) offsetof(bb_folder_exports, name),
#define BB_FOLDER_VOID BB_FOLDER_VALUE
#include "bb_folders_exports.inc"
#undef BB_FOLDER_VOID
#undef BB_FOLDER_VALUE
};

/* The module's own cartridge owner check (a request the module built names it, not the app's entry point). */
bool bbp_is_cartridge_verify(bbp_owner_result (*verify)(const char *, void *))
{
    return verify && (verify == bbp_verify_cartridge_owner ||
        (folders != (const bb_folder_exports *)(uintptr_t)1 && verify == folders->bbp_verify_cartridge_owner));
}

bool bb_folders_bind(const bb_folder_exports *api, uintptr_t base, size_t text_bytes, size_t slot_bytes)
{
    if (!bb_resident_data_in_range(api, sizeof(*api), base, slot_bytes))
        return false;
    uint32_t lo = (uint32_t)base + sizeof(bb_overlay_header);
    uint32_t hi = (uint32_t)base + text_bytes;
    for (size_t i = 0; i < sizeof export_offsets / sizeof export_offsets[0]; ++i) {
        uintptr_t address;
        memcpy(&address, (const uint8_t *)api + export_offsets[i], sizeof address);
        if (!bb_core_blob_code((uint32_t)address, lo, hi))
            return false;
    }
    if (!api->bind(&folder_imports))
        return false;
    folders = api;
    return true;
}

/* Each app entry point jumps through its slot of the module's export table with every argument register and
 * stack word untouched: three instructions and one literal (16 B), where a C body of the same call took 20-40 B of
 * the app's short code gaps. Only constant operands, so the naked bodies need no registers from the compiler. */
#define BB_FOLDER_VALUE(ret, name, params, args) \
    __attribute__((naked, noinline)) ret name params \
    { \
        __asm__ volatile("ldr r12, =%c0\n\tldr r12, [r12]\n\tldr pc, [r12, #%c1]\n\t.ltorg" \
            :: "i"(&folders), "i"(offsetof(bb_folder_exports, name))); \
    }
#define BB_FOLDER_VOID BB_FOLDER_VALUE
#include "bb_folders_exports.inc"
#undef BB_FOLDER_VOID
#undef BB_FOLDER_VALUE
#endif
