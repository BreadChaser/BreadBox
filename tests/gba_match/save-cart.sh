#!/bin/bash
# Build a self-contained cartridge outside the repository.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
out=${1:?usage: save-cart.sh OUTPUT_DIRECTORY}
mkdir -p "$out"
arm=${DEVKITARM:-/opt/devkitpro/devkitARM}/bin/arm-none-eabi-
"${arm}as" -mcpu=arm7tdmi "$root/tests/gba_match/save_cart.S" -o "$out/save-cart.o"
"${arm}ld" -Ttext=0x08000000 -e _start "$out/save-cart.o" -o "$out/save-cart.elf"
"${arm}objcopy" -O binary "$out/save-cart.elf" "$out/Save Bus.gba"
python3 - "$out/Save Bus.gba" "$root/systems/gba/gba_cart.c" <<'PY'
from pathlib import Path
import sys,re
p=Path(sys.argv[1]);b=bytearray(p.read_bytes())
logo=Path(sys.argv[2]).read_text().split("nintendo_logo[156] = {",1)[1].split("}",1)[0]
b[4:160]=bytes(int(x,16) for x in re.findall(r"0x([0-9a-fA-F]{2})",logo))
assert len(b)>=192
b[0xbd]=(-sum(b[0xa0:0xbd])-0x19)&255
b.extend(bytes(32768-len(b)));p.write_bytes(b)
PY
