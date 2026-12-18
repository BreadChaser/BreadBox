#!/usr/bin/env bash
# modules/resident/battery_pin.c reads and writes the comparison image stored after a state's core payload.
# The app may reference its accessors only from bb_save.o and battery_pin.o, with definitions in battery_pin.o.
# Usage: check-image-readers.sh OBJECT_DIR
set -euo pipefail
dir=${1:?object directory}
nm=${NM:-${DEVKITARM:-/opt/devkitpro/devkitARM}/bin/arm-none-eabi-nm}
[[ -x $nm ]] || nm=nm
status=0
for sym in battery_pin_image_copy battery_pin_image_adopt battery_pin_state_file; do
	users=$(cd "$dir" && "$nm" -A -- *.o 2>/dev/null | awk -v s="$sym" '$NF == s { split($1, a, ":"); print a[1] }' | sort -u | tr '\n' ' ')
	if [[ $users != 'battery_pin.o bb_save.o ' ]]; then
		echo "check-image-readers: $sym is mentioned by [$users], expected [battery_pin.o bb_save.o ]" >&2
		status=1
	fi
done
exit $status
