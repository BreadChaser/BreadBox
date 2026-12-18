static __attribute__((noinline,section(".bb_menu.text.setup_startup_wait")))
bool startup_wait(void (*run)(void *),void *context)
{
	if (!bb_platform_menu_running()) return false;
	Thread thread = threadCreate(run, context, 64 * 1024, 0x31, g_new3ds ? 2 : 0, false);
	if (!thread) return false;
	/* Storage has finished migrating the cache. Check its names while the
	 * content worker loads settings, before the index worker can start. */
	if (run == startup_read_content)
		first_scan = no_index || (safe_name(BBP_LIBRARY_INDEX_FILE,NULL) != SAFE_NAME_PRESENT &&
		             safe_name(BBP_LIBRARY_INDEX_FILE ".bak",NULL) != SAFE_NAME_PRESENT);
	/* Both LCD slots are already black. Let the worker wake us immediately
	 * while the picture is static, still checking APT and input each tick. */
	bool storage_picture = first_scan && !boot_forwarder;
	if (storage_picture) home_storage_frame(true);
	while (threadJoin(thread, storage_picture ? 0 : 16000000) != 0) {
		if (!bb_platform_menu_running()) {
			bb_platform_join_save(thread);
			if(!bb_exit_abandoned()) threadFree(thread);
			return false;
		}
		input_poll();
		if (boot_forwarder) bb_loading_tick(false);
		else if (first_scan) home_storage_frame(true);
	}
	threadFree(thread);
	return bb_platform_menu_running();
}

static BB_MENU_CODE bool startup_storage_with_picture(void)
{
	APT_CheckNew3DS(&g_new3ds);
	if (sw_o3ds) g_new3ds = false;
	if (!video_init()) return false;
	ui_init();
	if (!bb_platform_menu_running()) return false;
	home_storage_frame(first_scan);
	boot_mark("first picture");
	return startup_wait(startup_storage,NULL);
}
