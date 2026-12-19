# Sourced by host-suite scripts (sh or bash), from the repository root. In the folder layout's host profile
# (BB_HOST_PROFILE=folders_on, tools/build/host-tests.sh) GBA_FOLDER_SRC lists what the GBA folder code links beyond a
# suite's own GBA files: the mover, the generation journal, the folder proofs and the weak app fakes. Outside the profile
# it is empty and the suite builds exactly as before. HOST_MBEDTLS: the include flag, source and library of the host
# stand-in for mbedtls' SHA-256 (the NES owner digest), likewise empty outside the profile.
GBA_FOLDER_SRC=
HOST_MBEDTLS=
if [ "${BB_HOST_PROFILE:-}" = folders_on ]; then
	HOST_MBEDTLS="-Itests/common/host_mbedtls tests/common/host_mbedtls/sha256.c -lcrypto"
	GBA_FOLDER_SRC="app/services/bb_postcard_scan.c app/services/bb_slot_store.c app/services/bb_progress_owner.c app/services/bb_move.c app/services/bb_move_seed.c
		app/services/bb_move_tx.c app/services/bb_resync_cache.c app/services/bb_families.c app/services/bb_gen.c app/services/bb_gen_file.c
		app/services/bb_gen_io.c app/services/bbfs_posix.c systems/gba/gba_folder_proof.c
		tests/common/folder_profile_fakes.c"
fi
