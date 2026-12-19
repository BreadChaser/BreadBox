#!/usr/bin/env python3
"""Mark test-only $6000 RAM as SRAM so libretro exposes the status bytes."""
from pathlib import Path
import sys
from rom_sets import selected

root=Path(sys.argv[1])
roms=selected(root)
if not roms:
    raise SystemExit("selected test ROMs were not found")
for path in roms:
    data=bytearray(path.read_bytes())
    if len(data)<16 or data[:4]!=b"NES\x1a":
        continue
    data[6]|=2
    path.write_bytes(data)
print(f"marked {len(roms)} selected test ROM headers for libretro SRAM visibility")
