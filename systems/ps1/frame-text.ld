        /* Per-frame callers keep these helpers beside the frontend block.
           Each output slot is checked against the new layout reference. */
        __bb_hot_gte_start = ABSOLUTE(.);
        *pcsx_rearmed_libretro_ctr.a:(.bb_hot.text.gte)
        __bb_hot_gte_end = ABSOLUTE(.);
        . = ALIGN(32);
        __bb_hot_ps1_frameskip_fill_start = ABSOLUTE(.);
        *pcsx_rearmed_libretro_ctr.a:(.bb_hot.text.ps1_frameskip_fill)
        __bb_hot_ps1_frameskip_fill_end = ABSOLUTE(.);
        __bb_hot_ps1_frameskip_draw_start = ABSOLUTE(.);
        *pcsx_rearmed_libretro_ctr.a:(.bb_hot.text.ps1_frameskip_draw)
        __bb_hot_ps1_frameskip_draw_end = ABSOLUTE(.);
        *pcsx_rearmed_libretro_ctr.a:(.psx3d_cold.text.ndrc_vwait_cycles)
        *(.bb_frame.text.ps1)
        exec.o(.text.bb_ps1_exec_request)
        bb_smallheap.o(.text.__wrap_malloc .text.__wrap_free .text.__wrap_calloc .text.__wrap_realloc)
        /* Keep the card directory scan and its caller together. The load
           wrapper now handles worker reservations and lives with the other cold paths. */
        cards.o(.text.card_saves .text.card_pin_if_emptied)
        *(.pica_atlas_victim.text)
        __bb_hot_ps1_atlas_scan_start = ABSOLUTE(.);
        *(.bb_hot.text.ps1_atlas_scan)
        __bb_hot_ps1_atlas_scan_end = ABSOLUTE(.);
        *(.bb_gte_dpcs.text)
        *(.bb_ps1_helpers.text)
        *pcsx_rearmed_libretro_ctr.a:(.bb_ps1_helpers.text.ndrc)
