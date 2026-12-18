#!/usr/bin/env bash
# Compile the PS1 routes verbatim with a host thread and a small model core.
set -euo pipefail
cd "$(dirname "$0")/../.."
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
emu=systems/ps1/emu.c
python3 tests/look_equivalence/extract.py systems/ps1/ps1_bios.c __wrap_psxMemReset > "$out/reset.inc"
extract=tests/look_equivalence/extract.py
python3 "$extract" app/ui/bb_pause.c quick_notice quick_cart_notice bb_quick_wait > "$out/quick-wait.inc"
{
	sed -n '/^#define AUTOSAVE_RETRY_MS/,/^} autosave;/p; /^typedef struct.*hist_entry_t e; unsigned id/p; /^typedef struct { save_ref_t copy;/p; /^static const char earlier_continue/p; /^typedef enum { UNDO_NONE/,/^} undo;/p' "$emu"
	python3 "$extract" "$emu" state_ext state_head_ok emu_state_format file_id ref_of ref_entry sta_retire \
		write_file state_save_to save_put autosave_writer autosave_free autosave_min_ms autosave_failed autosave_collect autosave_wait \
		emu_prepare_state_load \
		state_load_impl state_load_run state_load_file state_load_at_launch state_load_from save_take safety_take safety_copy undo_set undo_resolve slot_paths \
		slot_leftovers undo_run load_safety ring_restore state_load slot_save_over card_put_back emu_debug_state continue_prompt
} > "$out/emu-load.inc"
python3 "$extract" systems/ps1/savestates.c state_thumb_write states_swap_slot slot_path postcard_valid postcard_format state_probe >"$out/probe.inc"
sed -n '/^static const char states_stale_load_osd/,/^static BB_MENU_CODE bool ps1_token_matches/{ /^static BB_MENU_CODE bool ps1_token_matches/!p; }' \
	systems/ps1/savestates.c > "$out/postcard-load.inc"
cc -std=gnu11 -Wall -Wextra -Werror -Wno-missing-field-initializers -g -fno-pie -no-pie -DBB_CARD_POSTCARD_TEST -DBB_QUICK_TEST \
	-fsanitize=address,undefined -pthread -ffunction-sections -fdata-sections -Wl,--gc-sections \
	-Wl,--wrap=malloc,--wrap=free,--wrap=fwrite \
	-I"$out" -Itests/app/host -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Isystems/ps1 \
	-Icore/include -Icore/deps/libretro-common/include \
	tests/postcard_open_fast/check_ps1_autosave.c overlays/backups/inventory.c app/ui/older_points.c systems/ps1/statefile.c app/ui/safefile.c app/ui/history.c -lz -o "$out/check"
mkdir "$out/quick" "$out/finished" "$out/writing"
timeout 40s "$out/check" "$out/quick" quick
timeout 20s "$out/check" "$out/finished"
timeout 20s "$out/check" "$out/writing" writing
