#!/usr/bin/env bash
# Rebuilds the three SIL-OFL display fonts shipped in assets/romfs/font/ (mono, pixel, rounded).
# Run inside the pinned build environment:  tools/build/container.sh bash tools/fonts/build-bcfnt.sh
# Needs the static TTFs in $FONT_SRC (default /tmp/bbfonts): the official Google Fonts variable files
# (github.com/google/fonts, ofl/jetbrainsmono, ofl/pixelifysans, ofl/nunito) cut to one weight with
#   fonttools varLib.instancer JetBrainsMono[wght].ttf wght=600 -o JetBrainsMono-SemiBold.ttf
#   fonttools varLib.instancer PixelifySans[wght].ttf wght=600 -o PixelifySans-SemiBold.ttf
#   fonttools varLib.instancer Nunito[wght].ttf wght=700 -o Nunito-Bold.ttf
# Each result is one 24 pt sheet of tools/fonts/whitelist.txt (~525 KiB, the same budget as hand.bcfnt).
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
src=${FONT_SRC:-/tmp/bbfonts}
mk=${MKBCFNT:-/opt/devkitpro/tools/bin/mkbcfnt}
for pair in JetBrainsMono-SemiBold:mono PixelifySans-SemiBold:pixel Nunito-Bold:rounded; do
	ttf=${pair%%:*}; out=${pair##*:}
	"$mk" -s 24 -w "$root/tools/fonts/whitelist.txt" -o "$root/assets/romfs/font/$out.bcfnt" "$src/$ttf.ttf"
done
ls -l "$root"/assets/romfs/font/*.bcfnt
