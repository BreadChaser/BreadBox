#!/usr/bin/env bash
set -euo pipefail
ulimit -c 0
cd "$(dirname "$0")/../.."
. tests/common/folder_profile.sh
out=$(mktemp -d)
python3 systems/nes/tests/make-rom.py "$out/fixture.nes"
python3 - "$out" <<'PY'
from pathlib import Path
import sys
import zipfile

out = Path(sys.argv[1])
rom = (out / "fixture.nes").read_bytes()

def make(name, entries, compression=zipfile.ZIP_DEFLATED):
    with zipfile.ZipFile(out / name, "w", compression) as archive:
        for member, data in entries:
            archive.writestr(member, data)

make("Same [USA].zip", [("Test.nes", rom)], zipfile.ZIP_STORED)
make("Replacement [Rev 2].zip", [("Test.nes", rom[:-1]+bytes([rom[-1]^1]))], zipfile.ZIP_STORED)
make("valid.zip", [("games/Original.NES", rom), ("notes.txt", b"test")])
(out / "Game [USA].nes").write_bytes(rom)
make("Game [USA].zip", [("Folder/Inner [USA].nes", rom)])
make("Other [Rev 1].zip", [("Folder/Inner [USA].nes", rom[:-1] + bytes([rom[-1] ^ 1]))])
make("empty.zip", [])
make("ambiguous.zip", [("first.nes", rom), ("second.nes", rom)])
make("not-a-game.zip", [("invalid.nes", bytes(32))])
make("oversize.zip", [("huge.nes", rom + bytes(16 * 1024 * 1024))])
make("replaced.zip", [("Original.NES", rom[:-1] + bytes([rom[-1] ^ 0xff]))])
make("wrong-crc.zip", [("Original.NES", rom)], zipfile.ZIP_STORED)
bad = out / "wrong-crc.zip"
data = bytearray(bad.read_bytes())
start = data.index(rom)
data[start + len(rom) - 1] ^= 1
bad.write_bytes(data)
(out / "truncated.zip").write_bytes((out / "valid.zip").read_bytes()[:-22])
PY
cc -std=gnu11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
 -Iinclude/breadbox -Isystems/nes tests/nes_cart/check.c systems/nes/nes_cart.c $HOST_MBEDTLS -Wl,--wrap=unzOpenCurrentFile,--wrap=unzReadCurrentFile -lminizip -lz -o "$out/check"
(cd "$out" && ./check)
