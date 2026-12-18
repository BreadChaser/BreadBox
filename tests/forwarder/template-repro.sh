#!/usr/bin/env bash
# Run with the pinned ARM SDK and CIA tools, after the ordinary release build.
set -euo pipefail
cd "$(dirname "$0")/../.."
work=$(mktemp -d "$PWD/build/3ds/forwarder-repro.XXXXXX")
trap 'rm -rf "$work"' EXIT
for dir in first second; do
    make -s -C apps/forwarder template OUT="$work/$dir" \
        MAKEROM="${MAKEROM:-makerom}" BANNERTOOL="${BANNERTOOL:-bannertool}"
done
for system in template ps1 gba gb nes snes; do
    cmp "$work/first/$system.cia" "$work/second/$system.cia"
    cmp "build/3ds/forwarder/$system.cia" "$work/first/$system.cia"
    cmp "build/3ds/build-breadbox/package-romfs/forwarder/$system.cia" "$work/first/$system.cia"
done
# A mode-only repack must invalidate all six templates, in both directions.
for mode in 64MB 80MB; do
    make -s -C apps/forwarder template OUT="$work/first" OLD_MEMORY_MODE="$mode" \
        MAKEROM="${MAKEROM:-makerom}" BANNERTOOL="${BANNERTOOL:-bannertool}"
    for system in template ps1 gba gb nes snes; do
        if [[ $mode == 64MB ]]; then
            if cmp -s "$work/first/$system.cia" "$work/second/$system.cia"; then exit 1; fi
        else
            cmp "$work/first/$system.cia" "$work/second/$system.cia"
        fi
    done
done
bash tests/forwarder/run.sh --banner-directory build/3ds/forwarder
test ! -e assets/romfs/forwarder
echo 'forwarder template: independent builds identical and staged only for the installed app'
