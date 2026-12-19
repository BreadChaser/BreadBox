#!/usr/bin/env bash
set -euo pipefail
ulimit -c 0
cd "$(dirname "$0")/../.."
work=$(mktemp -d "${TMPDIR:-/tmp}/bb-forwarder.XXXXXX")
trap 'rm -rf "$work"' EXIT
"${CC:-cc}" -std=c11 -O1 -g -Wall -Wextra -Werror -fno-pie -no-pie \
	-fsanitize=address,undefined -Iinclude/breadbox -Ioverlays/forwarder \
	tests/forwarder/pack.c app/services/bb_forwarder{,_arg}.c overlays/forwarder/forwarder_banner.c \
	$(pkg-config --cflags --libs openssl) -o "$work/pack"
for check in transaction identity launch spine open; do
	sources=(app/services/bb_forwarder{,_arg}.c overlays/forwarder/forwarder_banner.c)
	case "$check" in
		open) sources=() ;;
		transaction) sources+=(app/services/bb_forwarder_tx.c) ;;
		identity) sources+=(systems/ps1/{ps1_forwarder,ps1_forwarder_disc,saveid}.c app/ui/boxart.c
			app/services/bb_forwarder_{search,icon}.c) ;;
		spine) sources=(app/ui/forwarder_add.c app/services/bb_forwarder_{arg,icon}.c
			overlays/forwarder/forwarder_{spine,banner}.c) ;;
		launch) sources=(app/ui/forwarder_launch.c app/services/bb_forwarder_{search,arg}.c) ;;
	esac
	"${CC:-cc}" -std=gnu11 -O1 -g -Wall -Wextra -Werror -fno-pie -no-pie \
		-ffunction-sections -fdata-sections -Wl,--gc-sections -fsanitize=address,undefined -Iinclude/breadbox -Ioverlays/forwarder -Iapp/ui -Itests/app/host -Iplatform/3ds -Icore/deps/libretro-common/include \
		"tests/forwarder/$check.c" "${sources[@]}" $(pkg-config --cflags --libs openssl) -o "$work/$check"
done
"${CC:-cc}" -std=gnu11 -O1 -g -Wall -Wextra -Werror -fno-pie -no-pie \
	-fsanitize=address,undefined -Iinclude/breadbox -Ioverlays/forwarder_media -Iapp/ui \
	tests/forwarder/media.c overlays/forwarder_media/{fw_clip,fw_wav,fw_ps1_audio,fw_jpeg,fw_snapshot,fw_qr}.c \
	app/ui/qrcode.c -lm -o "$work/media"
"${CC:-cc}" -std=gnu11 -O1 -g -Wall -Wextra -Werror -fno-pie -no-pie \
	-fsanitize=address,undefined -Iinclude/breadbox -Ioverlays/forwarder_media \
	tests/forwarder/ui_model.c overlays/forwarder_media/fw_ui_model.c -o "$work/ui_model"
"${CC:-cc}" -std=gnu11 -O1 -g -Wall -Wextra -Werror -fno-pie -no-pie \
	-DBB_FORWARDER_MEDIA_OVERLAY_BUILD -fsanitize=address,undefined -Iinclude/breadbox -Ioverlays/forwarder_media \
	tests/forwarder/ui_screen.c overlays/forwarder_media/{fw_ui_screen,fw_ui_model,fw_clip,fw_wav,fw_ps1_audio,fw_jpeg,fw_snapshot,fw_qr}.c \
	-o "$work/ui_screen"
"${CC:-cc}" -std=gnu11 -O1 -g -Wall -Wextra -Werror -fno-pie -no-pie \
	-fsanitize=address,undefined -DBBP_ROOT='"ledger-root"' -Iinclude/breadbox -Ioverlays/forwarder -Iapp/ui \
	-Itests/app/host -Iplatform/3ds -Iapp/services -Icore/deps/libretro-common/include \
	tests/forwarder/ledger_sd.c app/services/bb_forwarder{,_arg,_tx}.c overlays/forwarder/forwarder_banner.c \
	app/ui/safefile.c $(pkg-config --cflags --libs openssl) -o "$work/ledger_sd"
"${CC:-cc}" -std=c11 -O1 -g -Wall -Wextra -Werror -fno-pie -no-pie \
	-fsanitize=address,undefined -Itests/forwarder/ctr -Iplatform/3ds tests/forwarder/wait.c -o "$work/wait"
"${CC:-cc}" -std=c11 -O1 -g -Wall -Wextra -Werror -fno-pie -no-pie \
	-fsanitize=address,undefined -Itests/forwarder/ctr -Iplatform/3ds tests/forwarder/camera.c -o "$work/camera"
(cd "$work" && ./ledger_sd && ./identity && ./launch && ./media && ./ui_model && ./ui_screen && ./wait && ./camera && ./open)
"$work/spine"
python3 tests/forwarder/check.py "$work" "$@"
