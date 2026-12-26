/* Single list for typed exports, app trampolines and address validation. */
BB_FOLDER_VALUE(bool, bbg_dir_child,
    (const bbg_dir *d, const char *rel, char out[BBG_PATH]),
    (d, rel, out))
BB_FOLDER_VALUE(bbfs_rc, bbg_dir_folders,
    (const bbg_dir *d, bbg_inv *out),
    (d, out))
BB_FOLDER_VALUE(bbfs_rc, bbg_dir_hash,
    (const bbg_dir *d, const char *rel, uint64_t *size, uint32_t *crc, uint64_t *fnv),
    (d, rel, size, crc, fnv))
BB_FOLDER_VALUE(bbfs_rc, bbg_dir_inventory,
    (const bbg_dir *d, bbg_inv *out),
    (d, out))
BB_FOLDER_VALUE(bbfs_rc, bbg_dir_list,
    (const bbg_dir *d, const char *sub, bool (*visit)(const char *, bool, void *), void *context),
    (d, sub, visit, context))
BB_FOLDER_VALUE(bbfs_rc, bbg_dir_manifest,
    (const bbg_dir *d, const char *name, bbg_manifest *m),
    (d, name, m))
BB_FOLDER_VALUE(bbfs_rc, bbg_dir_matches,
    (const bbg_dir *d, const bbg_inv *expect),
    (d, expect))
BB_FOLDER_VALUE(bbfs_rc, bbg_dir_park,
    (const bbg_dir *d, const char *rel, const char *backup_dir, const char *label),
    (d, rel, backup_dir, label))
BB_FOLDER_VALUE(bbfs_rc, bbg_dir_rename,
    (const bbg_dir *d, const char *rel, const char *to),
    (d, rel, to))
BB_FOLDER_VALUE(bbfs_rc, bbg_dir_slurp,
    (const bbg_dir *d, const char *rel, size_t cap, char **out, size_t *len),
    (d, rel, cap, out, len))
BB_FOLDER_VALUE(bbfs_rc, bbg_dir_stat,
    (const bbg_dir *d, const char *rel, bool *is_dir),
    (d, rel, is_dir))
BB_FOLDER_VALUE(bbfs_rc, bbg_hash,
    (const char *path, uint64_t *size, uint32_t *crc, uint64_t *fnv),
    (path, size, crc, fnv))
BB_FOLDER_VALUE(bool, bbg_inv_add,
    (bbg_inv *v, const char *rel, uint64_t size, uint32_t crc, uint64_t fnv),
    (v, rel, size, crc, fnv))
BB_FOLDER_VOID(void, bbg_inv_free,
    (bbg_inv *v),
    (v))
BB_FOLDER_VOID(void, bbg_inv_sort,
    (bbg_inv *v),
    (v))
BB_FOLDER_VALUE(bool, bbg_is_control,
    (const char *rel),
    (rel))
BB_FOLDER_VALUE(bbfs_rc, bbg_list_names,
    (const char *container, bool (*visit)(const char *, bool, void *), void *context),
    (container, visit, context))
BB_FOLDER_VALUE(bbg_dir_state, bbg_make_dir,
    (const char *path, bbg_dir *out),
    (path, out))
BB_FOLDER_VOID(void, bbg_manifest_free,
    (bbg_manifest *m),
    (m))
BB_FOLDER_VALUE(bbfs_rc, bbg_manifest_write,
    (const char *path, const bbg_manifest *m),
    (path, m))
BB_FOLDER_VALUE(bbfs_rc, bbg_mkdir_group,
    (const char *group),
    (group))
BB_FOLDER_VALUE(bbfs_rc, bbg_mkdir_ok,
    (const char *path),
    (path))
BB_FOLDER_VALUE(bbfs_rc, bbg_mkdirs,
    (const char *root, const char *rel),
    (root, rel))
BB_FOLDER_VALUE(bbg_dir_state, bbg_open_dir,
    (const bbg_game *g, const char *path, bbg_dir *out),
    (g, path, out))
BB_FOLDER_VALUE(bool, bbg_path,
    (char out[BBG_PATH], const char *a, const char *b),
    (out, a, b))
BB_FOLDER_VALUE(bbfs_rc, bbg_placeholder,
    (const char *path, bool make),
    (path, make))
BB_FOLDER_VALUE(bbfs_rc, bbg_put,
    (const char *dst, const char *src, const void *data, size_t len, uint64_t *size, uint32_t *crc, uint64_t *fnv),
    (dst, src, data, len, size, crc, fnv))
BB_FOLDER_VALUE(int, bbg_read_folder_save_name,
    (const char *folder, char out[BBG_SAVE_NAME]),
    (folder, out))
BB_FOLDER_VALUE(bool, bbg_rel_ok,
    (const char *rel),
    (rel))
BB_FOLDER_VALUE(bool, bbg_save_name_valid,
    (const char *n),
    (n))
BB_FOLDER_VALUE(bbfs_rc, bbg_source_size,
    (const char *path, uint64_t *size),
    (path, size))
BB_FOLDER_VALUE(bbfs_rc, bbg_tx_destination,
    (const char *tx_dir, char live[BBG_PATH]),
    (tx_dir, live))
BB_FOLDER_VOID(void, bbm_batch_cache_begin,
    (void),
    ())
BB_FOLDER_VOID(void, bbm_batch_cache_end,
    (void),
    ())
BB_FOLDER_VOID(void, bbm_batch_register_cleanup,
    (void (*fn)(void)),
    (fn))
BB_FOLDER_VALUE(bool, bbm_battery_seal_write,
    (const char *battery_path),
    (battery_path))
BB_FOLDER_VALUE(int, bbm_cache_path_lookup,
    (const char *path, bool *is_dir, uint64_t *size),
    (path, is_dir, size))
BB_FOLDER_VALUE(bool, bbm_plan_key_family,
    (const bbp_folder_owner *owner, const bbp_game *game, const char *legacy_key, bb_move_plan *out),
    (owner, game, legacy_key, out))
BB_FOLDER_VALUE(bool, bbm_plan_route,
    (const bbp_folder_owner *owner, bbp_legacy_result (*check_legacy)(void *), void *legacy_context, bb_move_plan *out),
    (owner, check_legacy, legacy_context, out))
BB_FOLDER_VOID(void, bbm_receipt_free,
    (bbm_receipt_data *rd),
    (rd))
BB_FOLDER_VALUE(bbm_sync, bbm_resync_ex,
    (const char *folder, const bbm_game *game, const bbm_job *job, bbm_question *ask),
    (folder, game, job, ask))
BB_FOLDER_VALUE(bbm_sync, bbm_resync_ex_pre,
    (const char *folder, const bbm_game *game, const bbm_job *job, bbm_question *ask,
     bbm_receipt_data *pre_rd, bool pre_from_fallback, bool pre_no_pending),
    (folder, game, job, ask, pre_rd, pre_from_fallback, pre_no_pending))
BB_FOLDER_VOID(void, bbm_set_cards,
    (const bbm_cards *c),
    (c))
BB_FOLDER_VOID(void, bb_progress_cards_install,
    (void),
    ())
BB_FOLDER_VALUE(bool, bb_setup_needs_save_move,
    (void),
    ())
BB_FOLDER_VOID(void, bb_setup_saves_start,
    (void),
    ())
BB_FOLDER_VOID(void, bb_setup_read_saves,
    (bb_setup_save_progress *out),
    (out))
BB_FOLDER_VALUE(bool, bbm_strip_recovery_suffix,
    (const char *name, char *out, size_t cap),
    (name, out, cap))
BB_FOLDER_VALUE(bbp_legacy_result, bbm_system_has_legacy,
    (const char *system_id, bool check_config),
    (system_id, check_config))
BB_FOLDER_VALUE(bool, bbm_write_clean_receipt,
    (const char *stage),
    (stage))
BB_FOLDER_VALUE(int, bbp_earlier_saves,
    (const bbp_folder_owner *owner),
    (owner))
BB_FOLDER_VOID(void, bbp_families_start,
    (void),
    ())
BB_FOLDER_VALUE(bool, bbp_first_move_complete,
    (const char *folder),
    (folder))
BB_FOLDER_VALUE(bbp_legacy_result, bbp_legacy_progress,
    (const bbp_game *games, size_t count),
    (games, count))
BB_FOLDER_VALUE(bool, bbp_owner_save_name,
    (const bbp_folder_owner *owner, char out[BBG_SAVE_NAME]),
    (owner, out))
BB_FOLDER_VALUE(bool, bbp_publish_game_folder,
    (char *out, size_t cap, const bbp_folder_owner *spec),
    (out, cap, spec))
BB_FOLDER_VALUE(bool, bbp_recorded_save_name,
    (const char *progress_dir, char *out, size_t cap),
    (progress_dir, out, cap))
BB_FOLDER_VOID(void, bbp_route_clear_declined,
    (void),
    ())
BB_FOLDER_VALUE(bool, bbp_route_stand_back,
    (bool has_lease),
    (has_lease))
BB_FOLDER_VALUE(bool, bbp_route_declined,
    (void),
    ())
BB_FOLDER_VALUE(bbp_route_result, bbp_route_key_family,
    (char *out, size_t cap, const bbp_folder_owner *owner, const bbp_game *game, const char *legacy_key, bool create),
    (out, cap, owner, game, legacy_key, create))
BB_FOLDER_VALUE(bbp_route_result, bbp_route_locked,
    (char *out, size_t cap, const bbp_folder_owner *owner, bbp_legacy_result (*check_legacy)(void *), void *legacy_context, bool create, route_lease *rl),
    (out, cap, owner, check_legacy, legacy_context, create, rl))
BB_FOLDER_VALUE(bool, bbp_route_spec,
    (bbg_game *g, const bbp_folder_owner *owner, const char *folder),
    (g, owner, folder))
BB_FOLDER_VALUE(int, bbp_settle_owner,
    (const bbp_folder_owner *owner, char *out, size_t cap, bool *moved),
    (owner, out, cap, moved))
BB_FOLDER_VALUE(int, bbp_tag_moved_by_other,
    (const char *system_folder, const char *tag, bbp_owner_result (*verify)(const char *, void *), void *context),
    (system_folder, tag, verify, context))
BB_FOLDER_VALUE(bbp_owner_result, bbp_verify_cartridge_owner,
    (const char *path, void *context),
    (path, context))
BB_FOLDER_VALUE(bbp_legacy_result, gba_legacy_foreign_proof,
    (const char *path,const gba_cart_id *cart,const char *id),
    (path, cart, id))
BB_FOLDER_VALUE(bbp_legacy_result, gba_legacy_route_proof,
    (const char *path,const gba_cart_id *cart,const char *id),
    (path, cart, id))
BB_FOLDER_VALUE(bool, gba_saveid_plan_candidate,
    (const char *path),
    (path))
BB_FOLDER_VOID(void, gba_saveid_plan_scope,
    (bool open),
    (open))
BB_FOLDER_VALUE(bool, gba_saveid_resolve_batch,
    (const char *path,gba_cart_id *cart_out),
    (path, cart_out))
BB_FOLDER_VALUE(bool, gba_saveid_resolve_verified,
    (const char *path,gba_cart_id *cart_out),
    (path, cart_out))
BB_FOLDER_VALUE(bool, bbg_tx_name,
    (const bbg_game *g, const char *name),
    (g, name))
BB_FOLDER_VALUE(bool, bbg_set_strong,
    (bbg_game *g, const void *record, size_t len),
    (g, record, len))
BB_FOLDER_VALUE(bbg_result, bbg_vacant_state,
    (const bbg_game *g),
    (g))
BB_FOLDER_VALUE(bbg_result, bbg_recover_find,
    (const bbg_game *g, char game_dir_out[BBG_PATH]),
    (g, game_dir_out))
BB_FOLDER_VALUE(bool, bbg_committed_next,
    (const bbg_game *g, char out[BBG_PATH]),
    (g, out))
BB_FOLDER_VALUE(bbg_result, bbg_save_name,
    (const bbg_game *g, char out[BBG_SAVE_NAME]),
    (g, out))
BB_FOLDER_VALUE(bbg_result, bbg_peek,
    (const bbg_game *g),
    (g))
BB_FOLDER_VALUE(bbg_result, bbg_recover,
    (const bbg_game *g),
    (g))
BB_FOLDER_VALUE(bbg_result, bbg_swap,
    (const bbg_game *g, const bbg_source *src),
    (g, src))
BB_FOLDER_VALUE(int, bbg_whole_list,
    (const bbg_game *g, bbg_whole *out, int max),
    (g, out, max))
BB_FOLDER_VALUE(bbg_result, bbg_restore,
    (const bbg_game *g, const char *whole_dir),
    (g, whole_dir))
BB_FOLDER_VALUE(bbg_result, bbg_hold_restore,
    (const bbg_game *g, const char *whole_dir),
    (g, whole_dir))
BB_FOLDER_VALUE(bbp_scan_result, bbp_scan_directory,
    (const char *path, bbp_scan_visit visit, void *context, unsigned batch, bool *present),
    (path, visit, context, batch, present))
BB_FOLDER_VALUE(bool, bbp_scan_state_slots,
    (const char *base, uint32_t *present, uint32_t *recovery),
    (base, present, recovery))
BB_FOLDER_VALUE(bool, gba_save_scan_active,
    (void),
    ())
BB_FOLDER_VOID(void, gba_save_scan_end,
    (void),
    ())
BB_FOLDER_VOID(void, gba_save_scan_begin,
    (void),
    ())
BB_FOLDER_VALUE(bool, gba_save_scan_visit,
    (unsigned folder, const char *prefix, gba_save_visit visit, void *arg),
    (folder, prefix, visit, arg))
BB_FOLDER_VOID(void, gba_save_scan_changed,
    (const char *path),
    (path))
BB_FOLDER_VALUE(bool, gba_save_scan_absent,
    (const char *path),
    (path))
BB_FOLDER_VALUE(bool, gba_save_scan_folder_listed,
    (const char *folder),
    (folder))
BB_FOLDER_VALUE(bbp_route_result, gba_saveid_progress_route,
    (const char *path,const gba_cart_id *cart,char *folder,size_t cap,bool create),
    (path, cart, folder, cap, create))
BB_FOLDER_VALUE(bool, gba_saveid_read_rom_owner,
    (const char *owner_file,char path_out[512],gba_cart_id *cart_out),
    (owner_file, path_out, cart_out))
BB_FOLDER_VALUE(bool, gba_saveid_has_legacy,
    (void),
    ())
BB_FOLDER_VALUE(bool, gba_saveid_plan_path,
    (const char *path,bb_move_plan *out),
    (path, out))
BB_FOLDER_VALUE(bool, gba_rom_owner_new_path,
    (const char *path,char file[512]),
    (path, file))
BB_FOLDER_VALUE(bool, gba_saveid_record_absent_cached,
    (const char *file),
    (file))
BB_FOLDER_VOID(void, gba_saveid_owner_memo,
    (bool on),
    (on))
BB_FOLDER_VALUE(int, gba_saveid_path_owner,
    (const char *path,char path_out[512],gba_cart_id *cart_out),
    (path, path_out, cart_out))
BB_FOLDER_VALUE(bool, gba_record_rom_owner,
    (const char *path,const gba_cart_id *cart),
    (path, cart))
BB_FOLDER_VALUE(bool, gba_finish_adoption_record,
    (const char *path,const gba_cart_id *cart),
    (path, cart))
BB_FOLDER_VALUE(gba_rev_status, gba_adopt_folder_revision,
    (const char *path,const gba_cart_id *cart, char *folder_out,size_t cap),
    (path, cart, folder_out, cap))
BB_FOLDER_VALUE(int, gba_saveid_earlier_saves,
    (const char *path),
    (path))
BB_FOLDER_VALUE(int, gba_saveid_move_path,
    (const char *path),
    (path))
BB_FOLDER_VALUE(uint32_t, postcard_slots_present,
    (const char *base, bool (*exists)(unsigned)),
    (base, exists))
BB_FOLDER_VALUE(bool, postcard_archive_continue,
    (const char *path, const char *key, const char *magic, uint32_t (*saved)(const char *, const char *),
     hist_kind_t (*prior)(const char *,time_t *),hist_kind_t kind,const safe_format_t *keep_live, const postcard_metadata *meta),
    (path, key, magic, saved, prior, kind, keep_live, meta))
BB_FOLDER_VALUE(postcard_change, postcard_archive,
    (const char *path, const safe_format_t *fmt, const char *group, const char *ext, hist_kind_t kind,
     const postcard_metadata *meta, bool remove_slot),
    (path, fmt, group, ext, kind, meta, remove_slot))
BB_FOLDER_VALUE(postcard_change, postcard_archive_expected,
    (const char *path, const safe_format_t *fmt, const char *group, const char *ext, hist_kind_t kind,
     const postcard_metadata *meta, bool remove_slot, const void *expected),
    (path, fmt, group, ext, kind, meta, remove_slot, expected))
BB_FOLDER_VALUE(bool, postcard_preserve_unverified,
    (const char *path, const safe_format_t *fmt, const char *group, const char *ext),
    (path, fmt, group, ext))
BB_FOLDER_VALUE(postcard_result, postcard_preserve_expected,
    (const char *path, const safe_format_t *fmt, const char *group, const char *ext,
     const postcard_metadata *meta, const void *expected),
    (path, fmt, group, ext, meta, expected))
BB_FOLDER_VALUE(bool, postcard_last_deleted,
    (const char *group, const char *base, const char *slot_prefix, hist_entry_t *out, unsigned *slot),
    (group, base, slot_prefix, out, slot))
BB_FOLDER_VALUE(postcard_result, postcard_restore,
    (const char *path, const hist_entry_t *entry),
    (path, entry))
BB_FOLDER_VALUE(bool, postcard_recover_toss_tree,
    (const char *states_root),
    (states_root))
BB_FOLDER_VALUE(bool, postcard_recover_toss_folder,
    (const char *game_folder),
    (game_folder))
BB_FOLDER_VALUE(bool, postcard_has_pending_toss,
    (const char *game_folder),
    (game_folder))
BB_FOLDER_VALUE(bool, postcard_recover_toss_saves,
    (const char *saves_root),
    (saves_root))
#ifdef BB_FOLDERS_NES
BB_FOLDER_VALUE(bool, bb_nes_progress_imported,
    (const bb_content_id *legacy),
    (legacy))
BB_FOLDER_VALUE(bool, bb_nes_import_progress,
    (const bb_content_id *cart, const bb_content_id *legacy, const char *save_dir),
    (cart, legacy, save_dir))
BB_FOLDER_VALUE(bool, bb_nes_loose_owner_ok,
    (const char *save_dir, const char *cart_key, const bb_nes_owner *owner),
    (save_dir, cart_key, owner))
BB_FOLDER_VALUE(bool, bb_nes_claim_loose_owner,
    (const char *save_dir, const char *cart_key, const bb_nes_owner *owner),
    (save_dir, cart_key, owner))
BB_FOLDER_VALUE(bbp_route_result, bb_nes_progress_route,
    (char out[512], const bb_content_id *cart, const bb_content_id *legacy, const char *save_dir, const char *title, const bb_nes_owner *owner, bool create),
    (out, cart, legacy, save_dir, title, owner, create))
BB_FOLDER_VALUE(bbp_route_result, bb_nes_progress_route_as,
    (char out[512], const bb_content_id *cart, const bb_content_id *legacy, const char *save_dir, const char *title, const bb_nes_owner *owner, bool create, bool batch),
    (out, cart, legacy, save_dir, title, owner, create, batch))
BB_FOLDER_VALUE(int, bb_nes_earlier_saves,
    (const bb_content_id *cart, const bb_content_id *legacy, const bb_nes_owner *owner, const char *title),
    (cart, legacy, owner, title))
BB_FOLDER_VALUE(bool, bb_nes_plan_route,
    (const bb_content_id *cart, const bb_content_id *legacy, const char *save_dir, const bb_nes_owner *owner, bb_move_plan *out),
    (cart, legacy, save_dir, owner, out))
#endif
#if BB_PS1_FOLDERS
/* The PlayStation one-time mover: Setup's move worker and a launch's confirm step. */
BB_FOLDER_VALUE(bool, ps1_name_ambiguous, (const char *save_name), (save_name))
BB_FOLDER_VALUE(bbp_route_result, ps1_route_for_save,
    (const char *path, const char *save_name, char *folder, size_t cap),
    (path, save_name, folder, cap))
BB_FOLDER_VALUE(bbp_route_result, ps1_launch_folder_for_save,
    (const char *path, const char *save_name, ps1_launch_folder *out),
    (path, save_name, out))
BB_FOLDER_VALUE(int, ps1_card_owner, (const char *name), (name))
BB_FOLDER_VALUE(int, ps1_earlier_saves,
    (const char *path),
    (path))
BB_FOLDER_VALUE(bool, ps1_has_legacy,
    (void),
    ())
BB_FOLDER_VOID(void, ps1_plan_scope,
    (bool open),
    (open))
BB_FOLDER_VALUE(bool, ps1_plan_path,
    (const char *path, bb_move_plan *out),
    (path, out))
BB_FOLDER_VALUE(int, ps1_move_path,
    (const char *path),
    (path))
/* The PlayStation launch steps (pinned run_game and emu_run_game call their trampolines) and the session's paths. */
BB_FOLDER_VOID(void, ps1_launch_saveid_begin,
    (const char *path, const char *base, char *name, size_t len),
    (path, base, name, len))
BB_FOLDER_VOID(void, ps1_launch_settings,
    (const char *game),
    (game))
BB_FOLDER_VALUE(bool, ps1_launch_saveid_confirm,
    (const char *serial, char *name, size_t len, bool *created),
    (serial, name, len, created))
BB_FOLDER_VALUE(bool, ps1_launch_cards_question,
    (void),
    ())
BB_FOLDER_VOID(void, ps1_launch_ended,
    (bool ok),
    (ok))
BB_FOLDER_VALUE(int, ps1_route_progress,
    (char *out, size_t cap, const char *dir, const char *key, const char *ext),
    (out, cap, dir, key, ext))
BB_FOLDER_VALUE(int, ps1_route_settings,
    (char *out, size_t cap, const char *key),
    (out, cap, key))
BB_FOLDER_VALUE(int, ps1_route_backup_group,
    (char *out, size_t cap, const char *key),
    (out, cap, key))
BB_FOLDER_VALUE(bool, ps1_settings_bind,
    (const char *key, const char *folder),
    (key, folder))
BB_FOLDER_VALUE(const char *, ps1_settings_folder,
    (const char *key),
    (key))
BB_FOLDER_VOID(void, ps1_progress_clear,
    (void),
    ())
BB_FOLDER_VALUE(const char *, ps1_progress_active_dir,
    (void),
    ())
BB_FOLDER_VALUE(const char *, ps1_progress_active_backup_group,
    (void),
    ())
BB_FOLDER_VALUE(bool, ps1_progress_card_path,
    (char *out, size_t cap, const char *core_path),
    (out, cap, core_path))
BB_FOLDER_VALUE(int, ps1_progress_card_route,
    (char *out, size_t cap, const char *core_path),
    (out, cap, core_path))
BB_FOLDER_VALUE(const char *, ps1_progress_card_backup_group,
    (const char *core_path),
    (core_path))
BB_FOLDER_VALUE(bool, ps1_progress_cheat_in_folder,
    (char *out, size_t cap, const char *folder, const char *ext),
    (out, cap, folder, ext))
BB_FOLDER_VALUE(bool, ps1_progress_cheat_path,
    (char *out, size_t cap, const char *key, const char *ext),
    (out, cap, key, ext))
BB_FOLDER_VALUE(bool, ps1_progress_is_routed,
    (const char *path),
    (path))
BB_FOLDER_VALUE(const char *, ps1_progress_ring_group,
    (const char *prefix),
    (prefix))
BB_FOLDER_VALUE(const char *, ps1_progress_slot_ring_ext,
    (const char *path, char buf[16]),
    (path, buf))
BB_FOLDER_VALUE(int, ps1_progress_slot_path,
    (char *out, size_t cap, const char *prefix, int slot, bool thm),
    (out, cap, prefix, slot, thm))
BB_FOLDER_VALUE(int, ps1_progress_slot_dir,
    (char *out, size_t cap, const char *folder, unsigned seen[2]),
    (out, cap, folder, seen))
BB_FOLDER_VALUE(bool, ps1_progress_list_slots,
    (const char *prefix, unsigned *mask_out, unsigned char *present_out),
    (prefix, mask_out, present_out))
BB_FOLDER_VALUE(bool, ps1_progress_find_deleted,
    (const char *group, void *entry_out, int *slot_out),
    (group, entry_out, slot_out))
#endif
#ifdef BB_FOLDERS_GB
BB_FOLDER_VALUE(uint32_t, bb_gb_crc32,
    (uint32_t crc, const void *data, size_t bytes),
    (crc, data, bytes))
BB_FOLDER_VALUE(size_t, bb_gb_arena_cartridge_bytes,
    (const unsigned char *head, size_t file_bytes),
    (head, file_bytes))
BB_FOLDER_VALUE(bool, bb_gb_arena_extra_option,
    (const char *word, size_t *bytes),
    (word, bytes))
BB_FOLDER_VALUE(size_t, bb_gb_arena_bytes_from,
    (const unsigned char *head, size_t file_bytes),
    (head, file_bytes))
BB_FOLDER_VALUE(bool, bb_gb_arena_bytes,
    (const char *path, size_t *bytes),
    (path, bytes))
BB_FOLDER_VALUE(const char *, bb_gb_refusal,
    (const char *path),
    (path))
BB_FOLDER_VOID(void, bb_gb_digest_begin,
    (bb_gb_digest *d, size_t size),
    (d, size))
BB_FOLDER_VOID(void, bb_gb_digest_add,
    (bb_gb_digest *d, const void *data, size_t bytes),
    (d, data, bytes))
BB_FOLDER_VALUE(bool, bb_gb_digest_key,
    (const bb_gb_digest *d, char key[BB_KEY_LEN], uint32_t *crc_out),
    (d, key, crc_out))
BB_FOLDER_VALUE(bool, bb_gb_storage_key,
    (const void *rom, size_t size, char key[BB_KEY_LEN], uint32_t *crc_out),
    (rom, size, key, crc_out))
BB_FOLDER_VALUE(bool, bb_gb_storage_key_path,
    (const char *path, char key[BB_KEY_LEN], uint32_t *crc_out, bool (*cancel)(void *), void *arg),
    (path, key, crc_out, cancel, arg))
BB_FOLDER_VOID(void, bb_gb_caption_read,
    (const uint8_t *header,bb_gb_caption *caption),
    (header, caption))
BB_FOLDER_VALUE(bool, bb_gb_stamp_read,
    (const char *path, bb_gb_stamp *stamp),
    (path, stamp))
BB_FOLDER_VOID(void, bb_gb_home_remember,
    (const char *path, const bb_gb_stamp *before, const char *listed, const char *key, uint32_t crc),
    (path, before, listed, key, crc))
BB_FOLDER_VALUE(bool, bb_gb_home_keys,
    (const char *path,char key[BB_KEY_LEN],uint32_t *crc,char sampled[BB_KEY_LEN], bb_gb_caption *caption,bool (*cancel)(void *),void *arg),
    (path, key, crc, sampled, caption, cancel, arg))
BB_FOLDER_VALUE(bool, bb_gb_home_key,
    (const char *path,char key[BB_KEY_LEN],uint32_t *crc,bool (*cancel)(void *),void *arg),
    (path, key, crc, cancel, arg))
BB_FOLDER_VALUE(bool, bb_gb_key_from_bytes,
    (const void *rom, size_t size, char key[BB_KEY_LEN]),
    (rom, size, key))
BB_FOLDER_VALUE(bool, bb_gb_sample,
    (const char *path,bb_content_id *id,bb_gb_caption *caption),
    (path, id, caption))
BB_FOLDER_VALUE(bool, bb_gb_accepts,
    (const void *rom, size_t size),
    (rom, size))
BB_FOLDER_VALUE(bool, bb_gb_path_is_color,
    (const char *path),
    (path))
BB_FOLDER_VOID(void, bb_gb_title_from_name,
    (const char *name, char *title, size_t cap),
    (name, title, cap))
BB_FOLDER_VOID(void, bb_gb_title_from_path,
    (const char *path, char *title, size_t cap),
    (path, title, cap))
BB_FOLDER_VALUE(bb_probe_result, bb_gb_probe,
    (const bb_probe_input *in, bb_entry *out),
    (in, out))
BB_FOLDER_VALUE(bool, bb_gb_identify,
    (const char *path, const bb_entry *entry, bb_content_id *id, char *error, size_t cap),
    (path, entry, id, error, cap))
#endif

/* Setup plans and runs the move on the index worker. Its polling port is lock-free. */
BB_FOLDER_VOID(void, bbm_progress_init,
    (bbm_progress_store *store),
    (store))
BB_FOLDER_VALUE(bool, bbm_progress_read,
    (const bbm_progress_store *store, bbm_progress *out),
    (store, out))
BB_FOLDER_VALUE(bbm_totals, bbm_move_all_planned,
    (bbm_progress_store *store, const bbm_plan_batch *batch),
    (store, batch))
BB_FOLDER_VALUE(int, bbp_slot_receipt_state,
    (const char *folder),
    (folder))
BB_FOLDER_VOID(void, bbg_hash_mem,
    (const void *data, size_t len, uint32_t *crc, uint64_t *fnv),
    (data, len, crc, fnv))
BB_FOLDER_VALUE(bbg_result, bbg_stage_file,
    (const bbg_dir *dir, const char *name, const void *data, size_t len, char *leaf),
    (dir, name, data, len, leaf))
BB_FOLDER_VALUE(bbg_result, bbg_install_file,
    (const bbg_dir *dir, const char *name, const char *leaf, const char *aside),
    (dir, name, leaf, aside))
BB_FOLDER_VALUE(bbg_result, bbg_recover_file,
    (const bbg_dir *dir, const char *name, const char *aside),
    (dir, name, aside))
BB_FOLDER_VALUE(int, bbp_visit_owner,
    (int (*shell_op)(const char *path), const char *path, bbp_owner_job job, void *context, bool read_only),
    (shell_op, path, job, context, read_only))
BB_FOLDER_VALUE(int, bbp_visit_owner_ex,
    (int (*shell_op)(const char *path), const char *path, bbp_owner_job job, void *context, bool read_only, unsigned mode),
    (shell_op, path, job, context, read_only, mode))
BB_FOLDER_VALUE(bool, bbp_slot_game,
    (const bbp_folder_owner *owner, const char *folder, bbp_game *out),
    (owner, folder, out))
BB_FOLDER_VALUE(bool, bbp_slot_peek,
    (const char *folder, bb_slot_manifest *out),
    (folder, out))
BB_FOLDER_VOID(void, bbp_set_slot_ops,
    (const bbp_slot_ops *ops),
    (ops))
BB_FOLDER_VOID(void, bbp_launch_begin,
    (unsigned slot),
    (slot))
BB_FOLDER_VALUE(int, bbp_launch_verified,
    (const char *folder, int result, unsigned number, uint32_t generation),
    (folder, result, number, generation))
BB_FOLDER_VALUE(const char *, bbp_launch_end,
    (void),
    ())
BB_FOLDER_VOID(void, bbp_continue_toss_recover,
    (bool on),
    (on))
BB_FOLDER_VALUE(bool, bbp_bind_launch_slot,
    (const bbp_folder_owner *owner, const char *folder, uint32_t lease),
    (owner, folder, lease))
