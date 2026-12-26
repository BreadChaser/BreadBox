"""Run both generated self-branches and compare the original cycle accounting."""
from pathlib import Path
import tempfile

import armcore

cc, qemu = armcore.toolchain()
with tempfile.TemporaryDirectory() as directory:
    out = Path(directory)
    reports = []
    for trial in (0, 1):
        work = out / str(trial)
        work.mkdir()
        check, cart = armcore.build(work, cc, 'self-branch.c', 'state-timing-cart.S',
                                   [f'-DBB_GBA_TRIAL_IDLE={trial}'])
        report = work / 'report'
        armcore.run(qemu, check, cart, report)
        reports.append(report.read_text())
    assert reports[0] == reports[1], reports
    print('ARM and Thumb self-branches used the intended emitter and preserved cycles, PC and flags')
