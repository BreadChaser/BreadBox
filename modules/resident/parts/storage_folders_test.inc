#if BB_NEW_GAME_FOLDERS
#include "bb_folders_api.h"
#endif

static void test_part_storage_folders(const bb_resident_exports *exp)
{
#if BB_NEW_GAME_FOLDERS
 const bb_folder_imports incomplete = {.error = m_errno};
 assert(!exp->folders->bind(NULL));
 assert(!exp->folders->bind(&incomplete));

 /* No entry is called here. A missing method anywhere must refuse the
  * entire table without replacing the previously bound one. */
 extern const bb_folder_imports *mod_folder_io;
 const bb_folder_imports *previous = mod_folder_io;
 bb_folder_imports full;
 memset(&full, 1, sizeof full);
 assert(exp->folders->bind(&full) && mod_folder_io == &full);
 bb_folder_imports missing = full;
#define BB_FOLDER_IMPORT(name) missing.name = NULL; assert(!exp->folders->bind(&missing)); missing.name = full.name;
#include "bb_folders_imports.inc"
#undef BB_FOLDER_IMPORT
 assert(mod_folder_io == &full);
 mod_folder_io = previous;

 /* This is the same method list the app uses to make its typed trampolines. */
#define BB_FOLDER_VALUE(ret, name, params, args) assert(exp->folders->name == name);
#define BB_FOLDER_VOID BB_FOLDER_VALUE
#include "bb_folders_exports.inc"
#undef BB_FOLDER_VOID
#undef BB_FOLDER_VALUE

 char live[BBG_PATH] = "stale";
 char save[BBG_SAVE_NAME] = "stale";
 assert(!exp->folders->bbg_tx_name(NULL, NULL));
#ifdef BB_FOLDERS_GB
 /* The resident cartridge adapter uses the same byte and seed conventions as
  * loose storage. Bind only the field this isolated probe needs. */
 const bb_folder_imports crc_io = {.crc32 = crc32};
 mod_folder_io = &crc_io;
 assert(exp->folders->bb_gb_crc32(0, "123456789", 9) == 0xcbf43926u);
 uint32_t prefix = exp->folders->bb_gb_crc32(0, "1234", 4);
 assert(exp->folders->bb_gb_crc32(prefix, "56789", 5) == 0xcbf43926u);
 assert(exp->folders->bb_gb_crc32(prefix, NULL, 0) == prefix);
 mod_folder_io = NULL;
#endif
 assert(exp->folders->bbg_recover_find(NULL, live) == BBG_BUSY && !live[0]);
 assert(exp->folders->bbg_save_name(NULL, save) == BBG_FAILED && !save[0]);
 assert(!exp->folders->postcard_recover_toss_saves(NULL));
 assert(!exp->folders->postcard_recover_toss_folder(NULL));
 assert(exp->folders->postcard_has_pending_toss(NULL));
#else
 (void)exp;
#endif
}
