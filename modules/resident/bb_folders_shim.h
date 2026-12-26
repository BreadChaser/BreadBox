/* Compile the shared storage bodies against the resident image's typed imports. */
#pragma once
#include "bb_folders_api.h"

extern const bb_folder_imports *mod_folder_io;

#undef BB_LATE_BSS
#define BB_LATE_BSS
#undef BB_MENU_CODE
#define BB_MENU_CODE
#undef BB_MENU_CONST
#define BB_MENU_CONST
#undef BB_MENU_DATA
#define BB_MENU_DATA

#undef errno
#define errno (*mod_folder_io->error())
#define bb_systems (mod_folder_io->systems)
#define bb_system_count (*mod_folder_io->system_count)
#undef FSDIR_Close
#define FSDIR_Close(...) mod_folder_io->FSDIR_Close(__VA_ARGS__)
#undef FSDIR_Read
#define FSDIR_Read(...) mod_folder_io->FSDIR_Read(__VA_ARGS__)
#undef FSUSER_CloseArchive
#define FSUSER_CloseArchive(...) mod_folder_io->FSUSER_CloseArchive(__VA_ARGS__)
#undef FSUSER_GetSdmcArchiveResource
#define FSUSER_GetSdmcArchiveResource(...) mod_folder_io->FSUSER_GetSdmcArchiveResource(__VA_ARGS__)
#undef FSUSER_OpenArchive
#define FSUSER_OpenArchive(...) mod_folder_io->FSUSER_OpenArchive(__VA_ARGS__)
#undef FSUSER_OpenDirectory
#define FSUSER_OpenDirectory(...) mod_folder_io->FSUSER_OpenDirectory(__VA_ARGS__)
#undef archive_getmtime
#define archive_getmtime(...) mod_folder_io->archive_getmtime(__VA_ARGS__)
#undef atoll
#define atoll(...) mod_folder_io->atoll(__VA_ARGS__)
#undef bbfs_close
#define bbfs_close(...) mod_folder_io->bbfs_close(__VA_ARGS__)
#undef bbfs_create
#define bbfs_create(...) mod_folder_io->bbfs_create(__VA_ARGS__)
#undef bbfs_free_bytes
#define bbfs_free_bytes(...) mod_folder_io->bbfs_free_bytes(__VA_ARGS__)
#undef bbfs_list
#define bbfs_list(...) mod_folder_io->bbfs_list(__VA_ARGS__)
#undef bbfs_mkdir
#define bbfs_mkdir(...) mod_folder_io->bbfs_mkdir(__VA_ARGS__)
#undef bbfs_open_read
#define bbfs_open_read(...) mod_folder_io->bbfs_open_read(__VA_ARGS__)
#undef bbfs_read
#define bbfs_read(...) mod_folder_io->bbfs_read(__VA_ARGS__)
#undef bbfs_rename
#define bbfs_rename(...) mod_folder_io->bbfs_rename(__VA_ARGS__)
#undef bbfs_rmdir
#define bbfs_rmdir(...) mod_folder_io->bbfs_rmdir(__VA_ARGS__)
#undef bbfs_stat
#define bbfs_stat(...) mod_folder_io->bbfs_stat(__VA_ARGS__)
#undef bbfs_sync
#define bbfs_sync(...) mod_folder_io->bbfs_sync(__VA_ARGS__)
#undef bbfs_unlink
#define bbfs_unlink(...) mod_folder_io->bbfs_unlink(__VA_ARGS__)
#undef bbfs_write
#define bbfs_write(...) mod_folder_io->bbfs_write(__VA_ARGS__)
#undef bbg_changes
#define bbg_changes(...) mod_folder_io->bbg_changes(__VA_ARGS__)
#undef bbg_ensure_boot
#define bbg_ensure_boot(...) mod_folder_io->bbg_ensure_boot(__VA_ARGS__)
#undef bbg_fence
#define bbg_fence(...) mod_folder_io->bbg_fence(__VA_ARGS__)
#undef bbg_folder_save_name
#define bbg_folder_save_name(...) mod_folder_io->bbg_folder_save_name(__VA_ARGS__)
#undef bbg_hex64
#define bbg_hex64(...) mod_folder_io->bbg_hex64(__VA_ARGS__)
#undef bbg_lease_drop
#define bbg_lease_drop(...) mod_folder_io->bbg_lease_drop(__VA_ARGS__)
#undef bbg_lease_take
#define bbg_lease_take(...) mod_folder_io->bbg_lease_take(__VA_ARGS__)
#undef bbg_lease_valid
#define bbg_lease_valid(...) mod_folder_io->bbg_lease_valid(__VA_ARGS__)
#undef bb_menu_saves_generation
#define bb_menu_saves_generation(...) mod_folder_io->bb_menu_saves_generation(__VA_ARGS__)
#undef bb_menu_saves_clear
#define bb_menu_saves_clear(...) mod_folder_io->bb_menu_saves_clear(__VA_ARGS__)
#undef bb_menu_saves_wait
#define bb_menu_saves_wait(...) mod_folder_io->bb_menu_saves_wait(__VA_ARGS__)
#undef bbg_names_held
#define bbg_names_held(...) mod_folder_io->bbg_names_held(__VA_ARGS__)
#undef bbg_names_lock
#define bbg_names_lock(...) mod_folder_io->bbg_names_lock(__VA_ARGS__)
#undef bbg_names_unlock
#define bbg_names_unlock(...) mod_folder_io->bbg_names_unlock(__VA_ARGS__)
#undef bbg_owner_id_drop
#define bbg_owner_id_drop(...) mod_folder_io->bbg_owner_id_drop(__VA_ARGS__)
#undef bbg_owner_id_peek_enter
#define bbg_owner_id_peek_enter(...) mod_folder_io->bbg_owner_id_peek_enter(__VA_ARGS__)
#undef bbg_owner_id_peek_leave
#define bbg_owner_id_peek_leave(...) mod_folder_io->bbg_owner_id_peek_leave(__VA_ARGS__)
#undef bbg_owner_id_read
#define bbg_owner_id_read(...) mod_folder_io->bbg_owner_id_read(__VA_ARGS__)
#undef bbg_new_id
#define bbg_new_id(...) mod_folder_io->bbg_new_id(__VA_ARGS__)
#undef bbg_now
#define bbg_now(...) mod_folder_io->bbg_now(__VA_ARGS__)
#undef bbm_cancel_pop
#define bbm_cancel_pop(...) mod_folder_io->bbm_cancel_pop(__VA_ARGS__)
#undef bbm_cancel_push
#define bbm_cancel_push(...) mod_folder_io->bbm_cancel_push(__VA_ARGS__)
#undef bbm_cancelled
#define bbm_cancelled(...) mod_folder_io->bbm_cancelled(__VA_ARGS__)
#undef bbm_resync_bounded
#define bbm_resync_bounded(...) mod_folder_io->bbm_resync_bounded(__VA_ARGS__)
#undef bbm_resync_bounded_pre
#define bbm_resync_bounded_pre(...) mod_folder_io->bbm_resync_bounded_pre(__VA_ARGS__)
#define bbm_publish_empty_wait (mod_folder_io->bbm_publish_empty_wait)
#undef bbp_families_set_blocked
#define bbp_families_set_blocked(...) mod_folder_io->bbp_families_set_blocked(__VA_ARGS__)
#undef bbp_settings_lock
#define bbp_settings_lock(...) mod_folder_io->bbp_settings_lock(__VA_ARGS__)
#undef bbp_families_use
#define bbp_families_use(...) mod_folder_io->bbp_families_use(__VA_ARGS__)
#undef bbp_bound_playthrough
#define bbp_bound_playthrough(...) mod_folder_io->bbp_bound_playthrough(__VA_ARGS__)
#undef bbp_bind_playthrough
#define bbp_bind_playthrough(...) mod_folder_io->bbp_bind_playthrough(__VA_ARGS__)
#undef bbp_playthrough_path
#define bbp_playthrough_path(...) mod_folder_io->bbp_playthrough_path(__VA_ARGS__)
#undef bbp_generated_key
#define bbp_generated_key(...) mod_folder_io->bbp_generated_key(__VA_ARGS__)
#undef bbp_launch_memory
#define bbp_launch_memory(...) mod_folder_io->bbp_launch_memory(__VA_ARGS__)
#undef bbp_new_state_base
#define bbp_new_state_base(...) mod_folder_io->bbp_new_state_base(__VA_ARGS__)
#undef bbp_owner_hex
#define bbp_owner_hex(...) mod_folder_io->bbp_owner_hex(__VA_ARGS__)
#undef bbp_path
#define bbp_path(...) mod_folder_io->bbp_path(__VA_ARGS__)
#undef bbp_progress_owner_path
#define bbp_progress_owner_path(...) mod_folder_io->bbp_progress_owner_path(__VA_ARGS__)
#undef bbp_progress_slot_dir
#define bbp_progress_slot_dir(...) mod_folder_io->bbp_progress_slot_dir(__VA_ARGS__)
#undef bbp_route_game_folder
#define bbp_route_game_folder(...) mod_folder_io->bbp_route_game_folder(__VA_ARGS__)
#undef bbp_shared_state_path
#define bbp_shared_state_path(...) mod_folder_io->bbp_shared_state_path(__VA_ARGS__)
#undef bbp_special_state_names
#define bbp_special_state_names (mod_folder_io->special_state_names)
#undef calloc
#define calloc(...) mod_folder_io->calloc(__VA_ARGS__)
#undef close
#define close(...) mod_folder_io->close(__VA_ARGS__)
#undef closedir
#define closedir(...) mod_folder_io->closedir(__VA_ARGS__)
#undef crc32
#define crc32(...) mod_folder_io->crc32(__VA_ARGS__)
#undef fclose
#define fclose(...) mod_folder_io->fclose(__VA_ARGS__)
#undef fdopen
#define fdopen(...) mod_folder_io->fdopen(__VA_ARGS__)
#undef ferror
#define ferror(...) mod_folder_io->ferror(__VA_ARGS__)
#undef fflush
#define fflush(...) mod_folder_io->fflush(__VA_ARGS__)
#undef fgetc
#define fgetc(...) mod_folder_io->fgetc(__VA_ARGS__)
#undef fileno
#define fileno(...) mod_folder_io->fileno(__VA_ARGS__)
#undef fopen
#define fopen(...) mod_folder_io->fopen(__VA_ARGS__)
#undef fread
#define fread(...) mod_folder_io->fread(__VA_ARGS__)
#undef free
#define free(...) mod_folder_io->free(__VA_ARGS__)
#undef fsMakePath
#define fsMakePath(...) mod_folder_io->fsMakePath(__VA_ARGS__)
#undef fsync
#define fsync(...) mod_folder_io->fsync(__VA_ARGS__)
#undef fwrite
#define fwrite(...) mod_folder_io->fwrite(__VA_ARGS__)
#undef history_added
#define history_added(...) mod_folder_io->history_added(__VA_ARGS__)
#undef history_list
#define history_list(...) mod_folder_io->history_list(__VA_ARGS__)
#undef history_next
#define history_next(...) mod_folder_io->history_next(__VA_ARGS__)
#undef history_now
#define history_now(...) mod_folder_io->history_now(__VA_ARGS__)
#undef gba_cart_cached
#define gba_cart_cached(...) mod_folder_io->gba_cart_cached(__VA_ARGS__)
#undef gba_cart_cached_for_launch
#define gba_cart_cached_for_launch(...) mod_folder_io->gba_cart_cached_for_launch(__VA_ARGS__)
#undef gba_cart_header
#define gba_cart_header(...) mod_folder_io->gba_cart_header(__VA_ARGS__)
#undef gba_cart_menu_check
#define gba_cart_menu_check(...) mod_folder_io->gba_cart_menu_check(__VA_ARGS__)
#undef gba_cart_identify
#define gba_cart_identify(...) mod_folder_io->gba_cart_identify(__VA_ARGS__)
#undef gba_cart_loose_header
#define gba_cart_loose_header(...) mod_folder_io->gba_cart_loose_header(__VA_ARGS__)
#undef gba_cart_remember
#define gba_cart_remember(...) mod_folder_io->gba_cart_remember(__VA_ARGS__)
#undef gba_cart_sample_matches
#define gba_cart_sample_matches(...) mod_folder_io->gba_cart_sample_matches(__VA_ARGS__)
#undef gba_cart_too_large
#define gba_cart_too_large(...) mod_folder_io->gba_cart_too_large(__VA_ARGS__)
#undef gba_first_write_cut
#define gba_first_write_cut(...) mod_folder_io->gba_first_write_cut(__VA_ARGS__)
#undef gba_legacy_claim_path
#define gba_legacy_claim_path(...) mod_folder_io->gba_legacy_claim_path(__VA_ARGS__)
#undef gba_legacy_claim_source
#define gba_legacy_claim_source(...) mod_folder_io->gba_legacy_claim_source(__VA_ARGS__)
#undef gba_legacy_find_names
#define gba_legacy_find_names(...) mod_folder_io->gba_legacy_find_names(__VA_ARGS__)
#undef gba_legacy_preferred
#define gba_legacy_preferred(...) mod_folder_io->gba_legacy_preferred(__VA_ARGS__)
#undef gba_played_record_valid
#define gba_played_record_valid (mod_folder_io->gba_played_record_valid)
#undef gba_rom_owner_path
#define gba_rom_owner_path(...) mod_folder_io->gba_rom_owner_path(__VA_ARGS__)
#undef gba_saveid_key
#define gba_saveid_key(...) mod_folder_io->gba_saveid_key(__VA_ARGS__)
#undef gba_saveid_owner
#define gba_saveid_owner(...) mod_folder_io->gba_saveid_owner(__VA_ARGS__)
#undef lstat
#define lstat(...) mod_folder_io->lstat(__VA_ARGS__)
#undef malloc
#define malloc(...) mod_folder_io->malloc(__VA_ARGS__)
#undef mkdir
#define mkdir(...) mod_folder_io->mkdir(__VA_ARGS__)
#undef open
#define open(...) mod_folder_io->open(__VA_ARGS__)
#undef opendir
#define opendir(...) mod_folder_io->opendir(__VA_ARGS__)
#undef qsort
#define qsort(...) mod_folder_io->qsort(__VA_ARGS__)
#undef readdir
#define readdir(...) mod_folder_io->readdir(__VA_ARGS__)
#undef realloc
#define realloc(...) mod_folder_io->realloc(__VA_ARGS__)
#undef rename
#define rename(...) mod_folder_io->rename(__VA_ARGS__)
#undef rmdir
#define rmdir(...) mod_folder_io->rmdir(__VA_ARGS__)
#undef safe_candidate_path
#define safe_candidate_path(...) mod_folder_io->safe_candidate_path(__VA_ARGS__)
#undef safe_candidates
#define safe_candidates(...) mod_folder_io->safe_candidates(__VA_ARGS__)
#undef safe_check_state_copy
#define safe_check_state_copy(...) mod_folder_io->safe_check_state_copy(__VA_ARGS__)
#undef safe_compare_files
#define safe_compare_files(...) mod_folder_io->safe_compare_files(__VA_ARGS__)
#undef safe_copy_stage
#define safe_copy_stage(...) mod_folder_io->safe_copy_stage(__VA_ARGS__)
#undef safe_load
#define safe_load(...) mod_folder_io->safe_load(__VA_ARGS__)
#define bb_gb_archive mod_folder_io->bb_gb_archive
#define safe_read_cancelled mod_folder_io->safe_read_cancelled
#undef safe_name
#define safe_name(...) mod_folder_io->safe_name(__VA_ARGS__)
#undef safe_park
#define safe_park(...) mod_folder_io->safe_park(__VA_ARGS__)
#undef safe_publish_fresh
#define safe_publish_fresh(...) mod_folder_io->safe_publish_fresh(__VA_ARGS__)
#undef safe_read_candidate
#define safe_read_candidate(...) mod_folder_io->safe_read_candidate(__VA_ARGS__)
#undef safe_read_exact
#define safe_read_exact(...) mod_folder_io->safe_read_exact(__VA_ARGS__)
#undef history_adopt_copies
#define history_adopt_copies(...) mod_folder_io->history_adopt_copies(__VA_ARGS__)
#undef history_archive_pending
#define history_archive_pending(...) mod_folder_io->history_archive_pending(__VA_ARGS__)
#undef safe_remove
#define safe_remove(...) mod_folder_io->safe_remove(__VA_ARGS__)
#undef safe_release
#define safe_release(...) mod_folder_io->safe_release(__VA_ARGS__)
#undef safe_verify
#define safe_verify(...) mod_folder_io->safe_verify(__VA_ARGS__)
#undef safe_output_buffer
#define safe_output_buffer(...) mod_folder_io->safe_output_buffer(__VA_ARGS__)
#undef safe_worker_note
#define safe_worker_note(...) mod_folder_io->safe_worker_note(__VA_ARGS__)
#undef safe_write
#define safe_write(...) mod_folder_io->safe_write(__VA_ARGS__)
#undef setvbuf
#define setvbuf(...) mod_folder_io->setvbuf(__VA_ARGS__)
#undef snprintf
#define snprintf(...) mod_folder_io->snprintf(__VA_ARGS__)
#undef sscanf
#define sscanf(...) mod_folder_io->sscanf(__VA_ARGS__)
#undef stat
#define stat(...) mod_folder_io->stat(__VA_ARGS__)
#undef strcasecmp
#define strcasecmp(...) mod_folder_io->strcasecmp(__VA_ARGS__)
#undef strcat
#define strcat(...) mod_folder_io->strcat(__VA_ARGS__)
#undef strncasecmp
#define strncasecmp(...) mod_folder_io->strncasecmp(__VA_ARGS__)
#undef strpbrk
#define strpbrk(...) mod_folder_io->strpbrk(__VA_ARGS__)
#undef time
#define time(...) mod_folder_io->time(__VA_ARGS__)
#undef unlink
#define unlink(...) mod_folder_io->unlink(__VA_ARGS__)
#undef vsnprintf
#define vsnprintf(...) mod_folder_io->vsnprintf(__VA_ARGS__)
#undef linearAlloc
#define linearAlloc(...) mod_folder_io->linearAlloc(__VA_ARGS__)
#undef linearFree
#define linearFree(...) mod_folder_io->linearFree(__VA_ARGS__)
#undef utf8_to_utf16
#define utf8_to_utf16(...) mod_folder_io->utf8_to_utf16(__VA_ARGS__)
#undef utf16_to_utf8
#define utf16_to_utf8(...) mod_folder_io->utf16_to_utf8(__VA_ARGS__)
#if BB_PS1_FOLDERS
#undef saveid_begin
#define saveid_begin(...) mod_folder_io->saveid_begin(__VA_ARGS__)
#undef saveid_plan_begin
#define saveid_plan_begin(...) mod_folder_io->saveid_plan_begin(__VA_ARGS__)
#undef saveid_confirm
#define saveid_confirm(...) mod_folder_io->saveid_confirm(__VA_ARGS__)
#undef saveid_refuse
#define saveid_refuse(...) mod_folder_io->saveid_refuse(__VA_ARGS__)
#undef config_game_begin
#define config_game_begin(...) mod_folder_io->config_game_begin(__VA_ARGS__)
#undef cards_question
#define cards_question(...) mod_folder_io->cards_question(__VA_ARGS__)
#undef ui_confirm_ok
#define ui_confirm_ok(...) mod_folder_io->ui_confirm_ok(__VA_ARGS__)
#undef dev_game_ended
#define dev_game_ended(...) mod_folder_io->dev_game_ended(__VA_ARGS__)
#undef history_set_alias
#define history_set_alias(...) mod_folder_io->history_set_alias(__VA_ARGS__)
#undef saveid_provisional
#define saveid_provisional (*mod_folder_io->saveid_provisional_ref)
#undef saveid_unreadable
#define saveid_unreadable (*mod_folder_io->saveid_unreadable_ref)
#undef atoi
#define atoi(...) mod_folder_io->atoi(__VA_ARGS__)
#undef strdup
#define strdup(...) mod_folder_io->strdup(__VA_ARGS__)
#endif
#undef fseek
#define fseek(...) mod_folder_io->fseek(__VA_ARGS__)
#undef ftell
#define ftell(...) mod_folder_io->ftell(__VA_ARGS__)
#undef ui_confirm_pick_n
#define ui_confirm_pick_n(...) mod_folder_io->ui_confirm_pick_n(__VA_ARGS__)
#undef ui_confirm_notice
#define ui_confirm_notice(...) mod_folder_io->ui_confirm_notice(__VA_ARGS__)
#undef ui_confirm_choice
#define ui_confirm_choice(...) mod_folder_io->ui_confirm_choice(__VA_ARGS__)
#undef ui_confirm_destructive
#define ui_confirm_destructive(...) mod_folder_io->ui_confirm_destructive(__VA_ARGS__)
#undef dev_remote_game
#define dev_remote_game(...) mod_folder_io->dev_remote_game(__VA_ARGS__)
#undef dev_game_refused
#define dev_game_refused(...) mod_folder_io->dev_game_refused(__VA_ARGS__)
#undef localtime
#define localtime(...) mod_folder_io->localtime(__VA_ARGS__)
#undef strftime
#define strftime(...) mod_folder_io->strftime(__VA_ARGS__)
#undef log_printf
#define log_printf(...) mod_folder_io->log_printf(__VA_ARGS__)
#undef ui_fit_copy
#define ui_fit_copy(...) mod_folder_io->ui_fit_copy(__VA_ARGS__)
#undef bb_index_get
#define bb_index_get(...) mod_folder_io->bb_index_get(__VA_ARGS__)
#undef bb_index_status
#define bb_index_status(...) mod_folder_io->bb_index_status(__VA_ARGS__)
#undef bb_index_cancelled
#define bb_index_cancelled(...) mod_folder_io->bb_index_cancelled(__VA_ARGS__)
#undef bb_index_count
#define bb_index_count(...) mod_folder_io->bb_index_count(__VA_ARGS__)
#undef bb_index_background_start
#define bb_index_background_start(...) mod_folder_io->bb_index_background_start(__VA_ARGS__)
#undef bb_index_defer_visible
#define bb_index_defer_visible(...) mod_folder_io->bb_index_defer_visible(__VA_ARGS__)
#undef bb_index_move_checkpoint
#define bb_index_move_checkpoint(...) mod_folder_io->bb_index_move_checkpoint(__VA_ARGS__)
#undef bb_writer_begin
#define bb_writer_begin(...) mod_folder_io->bb_writer_begin(__VA_ARGS__)
#undef bb_writer_end
#define bb_writer_end(...) mod_folder_io->bb_writer_end(__VA_ARGS__)
#undef bb_later_idle
#define bb_later_idle(...) mod_folder_io->bb_later_idle(__VA_ARGS__)
#undef bb_after_game_post_idle
#define bb_after_game_post_idle(...) mod_folder_io->bb_after_game_post_idle(__VA_ARGS__)
#undef bb_launch_requests
#define bb_launch_requests(...) mod_folder_io->bb_launch_requests(__VA_ARGS__)
#undef bb_save_final_failed
#define bb_save_final_failed(...) mod_folder_io->bb_save_final_failed(__VA_ARGS__)
#undef safe_begin
#define safe_begin(...) mod_folder_io->safe_begin(__VA_ARGS__)
#undef safe_finish
#define safe_finish(...) mod_folder_io->safe_finish(__VA_ARGS__)
#undef fputc
#define fputc(...) mod_folder_io->fputc(__VA_ARGS__)
#ifdef __arm__
#undef threadGetCurrent
#define threadGetCurrent(...) mod_folder_io->threadGetCurrent(__VA_ARGS__)
#endif
