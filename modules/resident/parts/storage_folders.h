struct bb_folder_exports;
bool bb_folders_bind(const struct bb_folder_exports *api, uintptr_t base,
                     size_t text_bytes, size_t slot_bytes);
