"""Exercise the production ARM stores with fake cache-flush and lookup hooks."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

tests = Path(__file__).resolve().parent
gba = tests.parents[1] / 'systems/gba'
cc = os.environ.get('ARM_TEST_CC') or shutil.which('arm-linux-gnueabihf-gcc')
qemu = os.environ.get('ARM_TEST_QEMU') or shutil.which('qemu-arm') or shutil.which('qemu-arm-static')
if not cc or not qemu:
    print('Set ARM_TEST_CC and ARM_TEST_QEMU.', file=sys.stderr)
    raise SystemExit(77)
with tempfile.TemporaryDirectory() as folder:
    executable = Path(folder) / 'check'
    for trial in (0, 1):
        subprocess.run([cc, '-O2', '-marm', '-static', '-Wl,--gc-sections',
                        f'-DBB_GBA_TRIAL_GOLF={trial}', str(tests/'ram-stores.S'),
                        '-I'+str(gba), str(gba/'gba_smc.c'), str(tests/'ram-stores.c'),
                        '-o', str(executable)], check=True)
        subprocess.run([qemu, str(executable)], check=True)
