/* The worker uses the same code and state in device and host builds. */
#include "covers_worker_io.h"

const bb_cover_worker_io *mod_cover_worker_io;
#define worker_io mod_cover_worker_io
void mod_cover_worker_bind(const struct bb_cover_worker_io *io)
{
 worker_io = NULL;
 if (!io)
  return;

#define COVER_PORT(field) if (!io->field) return;
#include "covers_worker_io.inc"
#undef COVER_PORT

 worker_io = io;
}
#define COVER_WORKER_REQUIRE_IO(result) do { if (!worker_io) return result; } while (0)

#define LightEvent_Signal (*worker_io->LightEvent_Signal)
#define LightEvent_WaitTimeout (*worker_io->LightEvent_WaitTimeout)
#define LightLock_Lock (*worker_io->LightLock_Lock)
#define LightLock_Unlock (*worker_io->LightLock_Unlock)
#define atoi (*worker_io->atoi)
#define bb_dns_curl (*worker_io->bb_dns_curl)
#define bb_dns_curl_done (*worker_io->bb_dns_curl_done)
#define bb_fetch_run (*worker_io->bb_fetch_run)
#define bb_system_by_id (*worker_io->bb_system_by_id)
#define bb_system_count (*worker_io->bb_system_count)
#define bb_systems (*worker_io->bb_systems)
extern bool mod_storage_pending(void);
extern bb_storage_result mod_storage_finish_bg(bool (*should_stop)(void));
#define bbp_storage_migration_pending mod_storage_pending
#define bbp_storage_finish_background mod_storage_finish_bg
#define boxart_candidates (*worker_io->boxart_candidates)
#define boxart_disc_serial (*worker_io->boxart_disc_serial)
#define boxart_miss_add (*worker_io->boxart_miss_add)
#define boxart_miss_known (*worker_io->boxart_miss_known)
#define boxart_miss_remove (*worker_io->boxart_miss_remove)
#define boxart_misses_save (*worker_io->boxart_misses_save)
#define boxart_name_known (*worker_io->boxart_name_known)
#define boxart_sanitize (*worker_io->boxart_sanitize)
#define boxart_stat_get (*worker_io->boxart_stat_get)
#define boxart_stat_set (*worker_io->boxart_stat_set)
#define boxart_user_clear (*worker_io->boxart_user_clear)
#define boxart_user_get (*worker_io->boxart_user_get)
#define boxart_user_set (*worker_io->boxart_user_set)
#define calloc (*worker_io->calloc)
#define color_one_read (*worker_io->color_one_read)
#define cover_game (*worker_io->cover_game)
#define cover_slot (*worker_io->cover_slot)
#define cover_spine_slot (*worker_io->cover_spine_slot)
#define covers_aborted_count (*worker_io->covers_aborted_count)
#define covers_attempts (*worker_io->covers_attempts)
#define covers_buf_free (*worker_io->covers_buf_free)
#define covers_busy_workers (*worker_io->covers_busy_workers)
#define covers_cache_hits (*worker_io->covers_cache_hits)
#define covers_cache_path (*worker_io->covers_cache_path)
#define covers_collection_finish (*worker_io->covers_collection_finish)
#define covers_core (*worker_io->covers_core)
#define covers_curl_share (*worker_io->covers_curl_share)
#define covers_datapack_claimed (*worker_io->covers_datapack_claimed)
#define covers_downloaded (*worker_io->covers_downloaded)
#define covers_failures (*worker_io->covers_failures)
#define covers_fill_finish (*worker_io->covers_fill_finish)
#define covers_fill_pick (*worker_io->covers_fill_pick)
#define covers_finish_slot_work (*worker_io->covers_finish_slot_work)
#define covers_focus_game (*worker_io->covers_focus_game)
#define covers_generated_front (*worker_io->covers_generated_front)
#define covers_inflight_has (*worker_io->covers_inflight_has)
#define covers_job_allowed (*worker_io->covers_job_allowed)
#define covers_key_hash (*worker_io->covers_key_hash)
#define covers_lane_clear_transfer (*worker_io->covers_lane_clear_transfer)
#define covers_lane_transfer (*worker_io->covers_lane_transfer)
#define covers_last_curl (*worker_io->covers_last_curl)
#define covers_last_http (*worker_io->covers_last_http)
#define covers_legacy_path (*worker_io->covers_legacy_path)
#define covers_link_target (*worker_io->covers_link_target)
#define covers_list_lock (*worker_io->covers_list_lock)
#define covers_load_cached_logo (*worker_io->covers_load_cached_logo)
#define covers_lock (*worker_io->covers_lock)
#define covers_logos (*worker_io->covers_logos)
#define covers_mark_decode (*worker_io->covers_mark_decode)
#define covers_miss_skips (*worker_io->covers_miss_skips)
#define covers_net_backoff (*worker_io->covers_net_backoff)
#define covers_net_retry_at (*worker_io->covers_net_retry_at)
#define covers_nthumbs (*worker_io->covers_nthumbs)
#define covers_offer_strap (*worker_io->covers_offer_strap)
#define covers_offline_note (*worker_io->covers_offline_note)
#define covers_online_note (*worker_io->covers_online_note)
#define covers_other_names (*worker_io->covers_other_names)
#define covers_own_pngs_ok (*worker_io->covers_own_pngs_ok)
#define covers_paused (*worker_io->covers_paused)
#define covers_publish_downloaded_logo (*worker_io->covers_publish_downloaded_logo)
#define covers_quit (*worker_io->covers_quit)
#define covers_repaint_front (*worker_io->covers_repaint_front)
#define covers_slots (*worker_io->covers_slots)
#define covers_spine_load (*worker_io->covers_spine_load)
#define covers_spine_pick (*worker_io->covers_spine_pick)
#define covers_state_lock (*worker_io->covers_state_lock)
#define covers_strap_stale (*worker_io->covers_strap_stale)
#define covers_thumb (*worker_io->covers_thumb)
#define covers_thumb_filled (*worker_io->covers_thumb_filled)
#define covers_thumb_find (*worker_io->covers_thumb_find)
#define covers_thumb_insert (*worker_io->covers_thumb_insert)
#define covers_thumb_made (*worker_io->covers_thumb_made)
#define covers_thumb_name (*worker_io->covers_thumb_name)
#define covers_thumb_tried (*worker_io->covers_thumb_tried)
#define covers_thumb_tried_n (*worker_io->covers_thumb_tried_n)
#define covers_thumbs (*worker_io->covers_thumbs)
#define covers_thumbs_dirty (*worker_io->covers_thumbs_dirty)
#define covers_thumbs_dirty_at (*worker_io->covers_thumbs_dirty_at)
#define covers_thumbs_loaded (*worker_io->covers_thumbs_loaded)
#define covers_thumbs_loading (*worker_io->covers_thumbs_loading)
#define covers_tslots (*worker_io->covers_tslots)
#define covers_upgrade_due (*worker_io->covers_upgrade_due)
#define covers_upgraded (*worker_io->covers_upgraded)
#define covers_url_escape (*worker_io->covers_url_escape)
#define covers_use_clock (*worker_io->covers_use_clock)
#define covers_wake (*worker_io->covers_wake)
#define curl_easy_cleanup (*worker_io->curl_easy_cleanup)
#define curl_easy_getinfo (*worker_io->curl_easy_getinfo)
#define curl_easy_init (*worker_io->curl_easy_init)
#define curl_easy_pause (*worker_io->curl_easy_pause)
#define curl_easy_setopt (*worker_io->curl_easy_setopt)
#define curl_multi_add_handle (*worker_io->curl_multi_add_handle)
#define curl_multi_cleanup (*worker_io->curl_multi_cleanup)
#define curl_multi_info_read (*worker_io->curl_multi_info_read)
#define curl_multi_init (*worker_io->curl_multi_init)
#define curl_multi_perform (*worker_io->curl_multi_perform)
#define curl_multi_poll (*worker_io->curl_multi_poll)
#define curl_multi_remove_handle (*worker_io->curl_multi_remove_handle)
#define datapack_due (*worker_io->datapack_due)
#define datapack_work (*worker_io->datapack_work)
#define decode_png (*worker_io->decode_png)
#define fclose (*worker_io->fclose)
#define fopen (*worker_io->fopen)
#define fread (*worker_io->fread)
#define free (*worker_io->free)
#define fwrite (*worker_io->fwrite)
#define g_new3ds (*worker_io->g_new3ds)
#define library_count (*worker_io->library_count)
#define library_get (*worker_io->library_get)
#define log_printf (*worker_io->log_printf)
#define logo_path (*worker_io->logo_path)
#define malloc (*worker_io->malloc)
#define mkdir (*worker_io->mkdir)
#define osGetTime (*worker_io->osGetTime)
#define own_png_find (*worker_io->own_png_find)
#define covers_user_load (*worker_io->covers_user_load)
#define own_pngs_scan (*worker_io->own_pngs_scan)
#define pack_cover (*worker_io->pack_cover)
#define read_cv2 (*worker_io->read_cv2)
#define remove (*worker_io->remove)
#define snprintf (*worker_io->snprintf)
#define spine_cards_listed (*worker_io->spine_cards_listed)
#define spine_cards_scan (*worker_io->spine_cards_scan)
#define spine_logo_decode (*worker_io->spine_logo_decode)
#define spine_logo_search (*worker_io->spine_logo_search)
#define spine_pack_read (*worker_io->spine_pack_read)
#define spine_pack_wants_read (*worker_io->spine_pack_wants_read)
#define spine_pack_wants_write (*worker_io->spine_pack_wants_write)
#define spine_pack_write (*worker_io->spine_pack_write)
#define stat(...) worker_io->stat(__VA_ARGS__)
#define svcSleepThread (*worker_io->svcSleepThread)
#define sw_nonet (*worker_io->sw_nonet)
#define thumbs_load (*worker_io->thumbs_load)
#define thumbs_save (*worker_io->thumbs_save)
#define write_cv2 (*worker_io->write_cv2)
#define write_transfer_progress (*worker_io->write_transfer_progress)
#ifdef BB_COVER_MULTIDB
#define covers_database (*worker_io->covers_database)
#define covers_database_count (*worker_io->covers_database_count)
#define covers_database_for_path (*worker_io->covers_database_for_path)
#endif
#ifdef BB_NES_STUDIO
#define covers_studio_spine_load (*worker_io->covers_studio_spine_load)
#endif
#ifdef BB_DATAPACK_FIXTURE
#define datapack_fixture_enabled (*worker_io->datapack_fixture_enabled)
#define datapack_fixture_fetch (*worker_io->datapack_fixture_fetch)
#endif
#ifdef HT_TRACE
#define ht_mark (*worker_io->ht_mark)
#endif

#undef BB_MENU_CODE
#undef BB_MENU_CONST
#undef BB_MENU_OBJECT_TEXT_CONST
#define BB_MENU_CODE
#define BB_MENU_CONST
#define BB_MENU_OBJECT_TEXT_CONST
#define COVERS_WORKER_SECTION(name)

#define covers_lane_close mod_cover_lane_close
#define covers_lane_free mod_cover_lane_free
#define covers_state_flush mod_cover_state_flush
#define covers_spine_download mod_cover_spine_download
#define covers_recipe_download mod_cover_recipe_download
#define covers_worker_main mod_covers_worker_main
