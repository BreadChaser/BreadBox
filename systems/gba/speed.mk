# One measured configuration for the 3DS core and its frontend, including release builds.
override gba_speed_flags := -DBB_GBA_TRIAL_SMC=1 -DBB_GBA_TRIAL_GOLF=1 \
    -DBB_GBA_TRIAL_SPARSE=1 -DBB_GBA_TRIAL_IRQ=1 \
    -DBB_GBA_TRIAL_SERIAL=1 -DBB_GBA_TRIAL_ROM_SYNC=1 \
    -DBB_GBA_TRIAL_MIXER=1 -DBB_GBA_TRIAL_MODE4=1 \
    -DBB_GBA_TRIAL_IMMEDIATES=1 -DBB_GBA_TRIAL_RAM_GROW=1 \
    -DBB_GBA_TRIAL_STABLE_JIT=1 -DBB_GBA_TRIAL_RETAIN=1
