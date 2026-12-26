/* GBA sections grouped by recorded transitions between functions. */
        __bb_gba_hot_tier1_size = ABSOLUTE(0x3000);
        __bb_gba_hot_tier1_reserve = ABSOLUTE(384);
        __bb_gba_hot_tier2_size = ABSOLUTE(0x10000);
        __bb_gba_hot_tier2_reserve = ABSOLUTE(1024);
        __bb_gba_hot_tier1_start = ABSOLUTE(.);
        *gba_core_blob.o(.gba_video.text.gba_merge_blend_arm)
        *gba_core_blob.o(.sys.gba.text.update_gba)
        *gba_core_blob.o(.sys.gba.text.update_serial)
        *gba_core_blob.o(.sys.gba.text._Z20render_scanline_textItL8rendtype1ELb0EEvjjjPvPKt)
        *gba_core_blob.o(.gba_video.text.gba_text_4bpp_full_over_arm)
        *gba_core_blob.o(.sys.gba.text._Z22render_scanline_bitmapIL8rendtype1EtLj4EhLj240ELj160EL11bm_rendmode0ELb0EEvjjPvPKt)
        *gba_core_blob.o(.sys.gba.text._Z24render_affine_backgroundIjL8rendtype2ELb0ELb0ELb1ELb0EEvjjjPKhjS2_PvPKt)
        *gba_core_blob.o(.sys.gba.text._Z20render_scanline_textItL8rendtype1ELb1EEvjjjPvPKt)
        *gba_core_blob.o(.gba_video.text.gba_text_4bpp_full_base_arm)
        *gba_core_blob.o(.gba_video.text.gba_merge_brightness_arm)
        *gba_core_blob.o(.gba_video.text.gba_text_4bpp_indx32_base_arm)
        *gba_core_blob.o(.sys.gba.text.sound_timer)
        *gba_core_blob.o(.gba_video.text.gba_text_4bpp_stck_base_arm)
        *gba_core_blob.o(.gba_video.text.gba_text_4bpp_stck_over_arm)
        *gba_core_blob.o(.sys.gba.text._ZL17gba_text_prep_armP14GbaTextArmArgsjjjPvPKtjb.constprop.1)
        *gba_core_blob.o(.sys.gba.text.check_and_raise_interrupts)
        *gba_core_blob.o(.sys.gba.text.sound_read_samples)
        *gba_core_blob.o(.sys.gba.text.arm_disect_imm_32bit.part.0)
        *gba_core_blob.o(.sys.gba.text.serial_next_event)
        *gba_core_blob.o(.sys.gba.text._ZL27render_scanline_conditionaljjPtj)
        __bb_gba_hot_tier1_end = ABSOLUTE(.);
        ASSERT(__bb_gba_hot_tier1_end - __bb_gba_hot_tier1_start
               <= __bb_gba_hot_tier1_size - __bb_gba_hot_tier1_reserve,
               "GBA tier 1 cannot keep its 384-byte reserve");
        . = MAX(ABSOLUTE(.), __bb_gba_hot_tier1_start + __bb_gba_hot_tier1_size);
        __bb_gba_hot_tier2_start = ABSOLUTE(.);
        *gba_core_blob.o(.sys.gba.text._Z20render_scanline_objsIjL8rendtype2EEvjjjPvPKt.isra.0)
        *gba_core_blob.o(.sys.gba.text._ZL21render_bitmap_effectsjjPtj)
        *gba_core_blob.o(.sys.gba.text.update_scanline)
        *gba_core_blob.o(.sys.gba.text._ZL22render_scanline_windowPt)
        *gba_core_blob.o(.sys.gba.text.gbc_sound_render_table)
        *gba_core_blob.o(.sys.gba.text.gbc_sound_step_counters)
        *gba_core_blob.o(.sys.gba.text.gbc_sound_render_noise_ch.constprop.0)
        *gba_core_blob.o(.sys.gba.text.render_gbc_sound)
        *gba_core_blob.o(.sys.gba.text.write_io_register16)
        *gba_core_blob.o(.sys.gba.text.write_io_register32)
        *gba_core_blob.o(.sys.gba.text.trigger_dma)
        *gba_core_blob.o(.gba_video.text.gba_text_4bpp_indx16_base_arm)
        *gba_core_blob.o(.sys.gba.text._Z20render_scanline_textItL8rendtype2ELb1EEvjjjPvPKt)
        *gba_core_blob.o(.sys.gba.text._ZL16render_w_effectsjjPtjPK19layer_render_struct.constprop.0)
        *gba_core_blob.o(.sys.gba.text)
        *gba_core_blob.o(.sys.gba.text.block_lookup_address_thumb)
        *gba_core_blob.o(.gba_video.text.gba_text_4bpp_indx16_over_arm)
        *gba_core_blob.o(.sys.gba.text._Z20render_scanline_textItL8rendtype2ELb0EEvjjjPvPKt)
        *gba_core_blob.o(.sys.gba.text.arm_block_ram)
        *gba_core_blob.o(.sys.gba.text.dma_transfer)
        *gba_core_blob.o(.sys.gba.text.block_lookup_address_arm)
        *gba_core_blob.o(.sys.gba.text._Z20render_scanline_textIjL8rendtype2ELb1EEvjjjPvPKt)
        *gba_core_blob.o(.sys.gba.text._Z24render_affine_backgroundIjL8rendtype2ELb0ELb0ELb0ELb0EEvjjjPKhjS2_PvPKt)
        *gba_core_blob.o(.sys.gba.text._Z22render_scanline_affineIjL8rendtype2ELb0EEvjjjPvPKt)
        *gba_core_blob.o(.sys.gba.text._Z20render_scanline_textIjL8rendtype3ELb1EEvjjjPvPKt)
        *gba_core_blob.o(.sys.gba.text._Z13render_objectItL8rendtype1ELb1ELb0EEvijPT_jjtPKt.constprop.0.isra.0)
        *gba_core_blob.o(.sys.gba.text.bb_dma_bulk_transfer)
        *gba_core_blob.o(.sys.gba.text.arm_prepare_load_reg_pc.part.0)
        *gba_core_blob.o(.sys.gba.text._Z20render_scanline_textIjL8rendtype3ELb0EEvjjjPvPKt)
        *gba_core_blob.o(.sys.gba.text.read_io_register16)
        *gba_core_blob.o(.sys.gba.text.block_lookup_translate_arm)
        *gba_core_blob.o(.sys.gba.text.check_interrupt)
        *gba_core_blob.o(.sys.gba.text.block_lookup_translate_thumb)
        *gba_core_blob.o(.sys.gba.text.write_io_register8)
        *gba_core_blob.o(.gba_video.text.gba_text_4bpp_indx32_over_arm)
        /* Keep 8bpp setup and its full-colour base kernel in adjacent cache lines. */
        *gba_core_blob.o(.sys.gba.text._ZL17gba_text_prep_armP14GbaTextArmArgsjjjPvPKtjb.constprop.0)
        *gba_core_blob.o(.gba_video.text.gba_text_8bpp_full_base_arm)
        *gba_core_blob.o(.gba_video.text.gba_text_8bpp_full_over_arm)
        *gba_core_blob.o(.gba_video.text.gba_text_8bpp_indx16_base_arm)
        *gba_core_blob.o(.gba_video.text.gba_text_8bpp_indx16_over_arm)
        *gba_core_blob.o(.gba_video.text.gba_text_8bpp_indx32_base_arm)
        *gba_core_blob.o(.gba_video.text.gba_text_8bpp_indx32_over_arm)
        *gba_core_blob.o(.gba_video.text.gba_text_8bpp_stck_base_arm)
        *gba_core_blob.o(.gba_video.text.gba_text_8bpp_stck_over_arm)
        *gba_core_blob.o(.sys.gba.text._Z13render_objectIjL8rendtype2ELb0ELb0EEvijPT_jjtPKt.isra.0)
        *gba_core_blob.o(.sys.gba.text._Z13render_objectItL8rendtype1ELb0ELb0EEvijPT_jjtPKt.isra.0)
        *gba_core_blob.o(.sys.gba.text._Z13render_objectItL8rendtype2ELb0ELb0EEvijPT_jjtPKt.isra.0)
        *gba_core_blob.o(.sys.gba.text.set_cpu_mode.constprop.0)
        /* This boundary had the fewest worst-case cache misses in replay. */
        . = ALIGN(0x100);
        *gba_core_blob.o(.sys.gba.text.sound_timer_queue32)
        *gba_core_blob.o(.sys.gba.text.flag_interrupt)
        *gba_core_blob.o(.sys.gba.text.set_cpu_mode)
        *gba_core_blob.o(.sys.gba.text.execute_arm_translate)
        *gba_core_blob.o(.sys.gba.text.gba_next_slice)
        *gba_core_blob.o(.sys.gba.text.raise_pending_interrupts)
        *gba_core_blob.o(.sys.gba.text.update_serial_if_active)
        *(.gba_mixer_channels.text)
        __bb_gba_hot_tier2_end = ABSOLUTE(.);
        ASSERT(__bb_gba_hot_tier2_end - __bb_gba_hot_tier2_start
               <= __bb_gba_hot_tier2_size - __bb_gba_hot_tier2_reserve,
               "GBA tier 2 cannot keep its 1 KiB reserve");
        . = MAX(ABSOLUTE(.), __bb_gba_hot_tier2_start + __bb_gba_hot_tier2_size);
