"""Run the scheduler scenarios with both build settings on x86 and ARMv6K."""
from pathlib import Path
from itertools import product
import subprocess
import tempfile

import armcore

cc, qemu = armcore.toolchain()
core = armcore.root / 'gba-core'
with tempfile.TemporaryDirectory() as folder:
    executable = Path(folder) / 'check'
    for compiler, flags, run in (
        ('cc', ['-fsanitize=address,undefined', '-no-pie'], []),
        (cc, ['-static', '-marm', '-march=armv6k', '-mfpu=vfp'], [qemu]),
    ):
        for trial, irq, serial in product((0, 1), repeat=3):
            subprocess.run([compiler, *flags, '-O2', '-DINLINE=inline', '-ffunction-sections', '-Wl,--gc-sections',
                            f'-DBB_GBA_TRIAL_SCHEDULER={trial}', f'-DBB_GBA_TRIAL_IRQ={irq}',
                            f'-DBB_GBA_TRIAL_SERIAL={serial}', '-I' + str(core),
                            '-I' + str(core / 'libretro/libretro-common/include'),
                            core / 'main.c', armcore.here / 'scheduler.c', '-o', executable], check=True)
            subprocess.run([*run, executable], check=True, timeout=20)
