        /* Large translators and other rarely executed variants follow the
           per-frame region without per-symbol padding. */
        *gba_core_blob.o(.sys.gba.text.translate_block_arm)
        *gba_core_blob.o(.sys.gba.text.translate_block_thumb)
        KEEP(*gba_core_blob.o(.sys.gba.text.load_bios))
        *gba_core_blob.o(.sys.gba.text .sys.gba.text.*)
        *gba_core_blob.o(.gba_video.text.* .gba_hole.text.* .gba_fade.text .gba_state.text)
