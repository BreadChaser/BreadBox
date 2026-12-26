#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../../.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
python3 - "$tmp/launch-entry.inc" <<'PYCODE'
from pathlib import Path
import sys
main=Path('app/ui/main.c').read_text()
ps1=Path('systems/ps1/sys_ps1.c').read_text()
emu=Path('systems/ps1/emu.c').read_text()
start=main.index('static bool start_game(')
missing=main[main.index('static BB_MENU_TEXT_CONST const char forwarder_missing'):start]   # the notice start_game shares with the shortcut start
Path(sys.argv[1]).write_text(missing+main[start:main.index('\n}',start)+2]+'\n'+
 next(line for line in Path('systems/ps1/emu.h').read_text().splitlines() if line.startswith('extern void covers_stop_prepared('))+'\n'+
 emu[emu.index('bool emu_run_game('):emu.index('#include "components/emu.inc"')]+
 ps1[ps1.index('static BB_MENU_CODE bool run_launch'):ps1.index('static ADAPTER bool state(')])
PYCODE
flags=(-std=gnu11 -Wall -Wextra -Wno-unused-function -Wno-unused-variable -Wno-misleading-indentation
       -g -fsanitize=address,undefined -pthread -DSAVE_WRITER_TEST
       -Itests/app/host/skip -Iapp/ui -Iinclude/breadbox -Iplatform/3ds -Isystems/gba -Itests/gba_saves -I"$tmp")
# Substitute GPU teardown ports while linking the production controller and save writer.
mkdir "$tmp/release"
cat > "$tmp/release/ports.h" <<'HDR'
#pragma once
#include <stdbool.h>
#include "bb_system.h"
bool bb_launch_take_prepared(void);
void bb_last_picture_release(void),shelf_kept_colors_seat(void);
void video_gpu_idle(void),covers_release_gpu(void),music_unload(void),icons_release(void),shelf_release(void);
void covers_release_logos(void),covers_kept_shelf_seat(void),shelf_scene_grain_release(void),statsview_release(void),ui_mark_release(void);
void room_scene_release(void),room_hands_release(void),room_scene_tv_maps_release(void),bb_home_image_release(void),bb_ingame_image_release(void);
bool home_release_cache(void);
void bb_mem_probe(const char *,const bb_system_t *);
void libui_release_menu(void),bb_whatsnew_exit(void);
#define PSX3D_COLD
#define BB_MENU_CODE
HDR
for header in covers bb_platform last_picture platform_video uisound icons shelf room bb_memprobe libui whatsnew statsview ui_mark; do
 printf '#include "ports.h"\n' > "$tmp/release/$header.h"
done
cc -I"$tmp/release" "${flags[@]}" -c platform/3ds/bb_menu_release.c -o "$tmp/release.o"
cc "${flags[@]}" -ffunction-sections -fdata-sections -c systems/gba/sys_gba_scan.c -o "$tmp/gba-scan.o"
cc "${flags[@]}" -Wl,--gc-sections tests/app/covers/launch.c app/ui/bb_session.c app/ui/bb_order.c "$tmp/release.o" "$tmp/gba-scan.o" \
 app/ui/bb_save.c app/ui/bb_later.c app/ui/older_points.c app/ui/battery_seal.c app/ui/bb_continue_read.c app/services/bb_paths.c app/ui/postcard_files.c app/ui/bb_final.c app/ui/save_writer.c app/ui/history.c \
 app/services/bb_dns.c app/ui/covers_png.c app/ui/covers_pack.c app/ui/boxart.c app/ui/bb_names.c app/ui/safefile.c \
 $(pkg-config --cflags --libs libpng libcurl) -lm -lz -Wl,--wrap=curl_multi_poll,--wrap=bb_save_settle_timeout,--wrap=covers_mark_decode -o "$tmp/check"
(cd "$tmp" && timeout 25s ./check)
