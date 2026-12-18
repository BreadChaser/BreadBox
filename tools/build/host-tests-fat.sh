#!/usr/bin/env bash
# tools/build/host-tests-fat.sh [suite ...]: host suites with every file they write on a real FAT file system.
#
# A 3DS SD card is FAT32: names are case-insensitive and case-preserving ("saves" and "Saves" are ONE folder), file
# times move in 2-second steps, and there are no symbolic or hard links. The file systems the other runs use (ext4,
# tmpfs, the emulator's host folder) are none of that. This mounts a FAT32 image with the Linux vfat driver (long
# names, shortname=mixed) and runs each suite in the pinned container (tools/build/container.sh, bubblewrap) with its
# scratch folder on the image; then the same suite with its scratch folder on the ordinary file system, so the two
# results sit side by side. The mount needs sudo and loop devices, which unprivileged containers lack.
#
#
# FAT_FS=vfat (default) is FAT itself. The host fixtures keep their fake SD card in a folder named "sdmc:", which FAT
# cannot hold (":" is not a FAT name character), so those suites cannot start there. FAT_FS=casefold runs them on an
# ext4 folder with the casefold attribute: case-insensitive and case-preserving like FAT, ":" allowed, but with links
# and 1 ns times (not FAT's 2 s).
#
#   bash tools/build/host-tests-fat.sh [suite ...]
#
# Default suites: the SD-folder, move, generation, owner, route and Save Slots ones. Results: fat-host/<suite>.fat.log,
# fat-host/<suite>.plain.log and fat-host/summary.txt (FAT_OUT changes the folder).
set -euo pipefail
cd "$(dirname "$0")/../.."
suites=("$@")
(( ${#suites[@]} )) || suites=(sd-paths ps1-save-move gen-tx owner-state route-sweep save-slots slot-map setup-work)
out=${FAT_OUT:-$PWD/fat-host}
mnt=$PWD/build/fat-mnt
mkdir -p "$out" "$mnt" build/plain-host
# A mount a stopped earlier run left behind.
while mountpoint -q "$mnt"; do sudo umount "$mnt"; done
fs=${FAT_FS:-vfat}
img=$out/$fs.img
root=$mnt
if [[ $fs == casefold ]]; then
	truncate -s 0 "$img"
	truncate -s "${FAT_MB:-3072}M" "$img"
	mkfs.ext4 -q -F -O casefold -E encoding=utf8 "$img"
	sudo mount -o loop "$img" "$mnt"
	trap 'sudo umount "$mnt" || true' EXIT
	sudo chown "$(id -u):$(id -g)" "$mnt"
	root=$mnt/cf
	mkdir "$root"
	chattr +F "$root"
elif [[ -n ${FAT_IMAGE:-} ]]; then
	# A blank FAT32 image formatted elsewhere (gzip allowed): for a machine without dosfstools or a network.
	if [[ $FAT_IMAGE == *.gz ]]; then gzip -dc "$FAT_IMAGE" > "$img"; else cp "$FAT_IMAGE" "$img"; fi
else
	mkfs=$(command -v mkfs.vfat || command -v mkfs.fat || true)
	[[ -n $mkfs ]] || { sudo apt-get install -y -qq dosfstools >/dev/null && mkfs=$(command -v mkfs.vfat); }
	truncate -s 0 "$img"
	truncate -s "${FAT_MB:-3072}M" "$img"
	"$mkfs" -F 32 -n BBFAT "$img" >/dev/null
fi
if [[ $fs == vfat ]]; then
	sudo mount -o "loop,uid=$(id -u),gid=$(id -g),fmask=0022,dmask=0022,shortname=mixed,utf8=1" "$img" "$mnt"
	trap 'sudo umount "$mnt" || true' EXIT
fi
# The point of the run: one folder under both spellings, or nothing here means anything.
mkdir "$root/Saves"
[[ -d $root/saves ]] || { echo 'host-tests-fat: the mount is not case-insensitive' >&2; exit 2; }
rmdir "$root/saves"
run_on() { # run_on <fat|plain> <suite>
	local where=$1 suite=$2 base
	if [[ $where == fat ]]; then base=${root#$PWD/}/$suite; else base=build/plain-host/$suite; fi
	mkdir -p "$base/tmp"
	if PSX3D_CONTAINER=bwrap bash tools/build/container.sh env HOST_TEST_OUT="/work/$base/out" TMPDIR="/work/$base/tmp" \
		bash tools/build/host-tests.sh "$suite" > "$out/$suite.$where.log" 2>&1; then echo PASS; else echo FAIL; fi
	rm -rf "$out/$suite.$where.d"
	cp -r "$base/out" "$out/$suite.$where.d" 2>/dev/null || true
}
: > "$out/summary.txt"
for suite in "${suites[@]}"; do
	fat=$(run_on fat "$suite")
	plain=$(run_on plain "$suite")
	printf '%-16s %s %s  ordinary %s\n' "$suite" "$fs" "$fat" "$plain" | tee -a "$out/summary.txt"
done
