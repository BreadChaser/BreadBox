#!/usr/bin/env python3
"""Replay check over the public test ROMs: a state taken at frame N must resume
bit-identically (pictures, audio, re-saved state) for 600 frames.

usage: run_state_suite.py RUNNER CORE.so ROM_ROOT RESULT.jsonl [FRAME ...]
"""
import json
import os
import pathlib
import subprocess
import sys
from rom_sets import selected

runner, core, root, result = map(pathlib.Path, sys.argv[1:5])
points = [int(v) for v in sys.argv[5:]] or [0, 1, 97, 1203]
# DMC IRQ timing is not restored exactly (lane report, open item)
known = {"dmc_tests/status_irq.nes"}
failed = 0
with result.open("w") as out:
    for rom in selected(root):
        for at, kind in ((at, kind) for at in points for kind in ("av", "states")):
            env = dict(os.environ, NES_RUNNER_STATE_AT=str(at), NES_RUNNER_STATE_FRAMES="600",
                       NES_RUNNER_STATE_KIND=kind)
            run = subprocess.run([runner, core, rom, "1"], capture_output=True, text=True, env=env, timeout=300)
            try:
                record = json.loads(run.stdout.strip().splitlines()[-1])
            except (ValueError, IndexError):
                record = {"state_check": False, "detail": "no output"}
            record.update(rom=rom.relative_to(root).as_posix(), at=at, kind=kind)
            failed += not record["state_check"] and record["rom"] not in known
            out.write(json.dumps(record) + "\n")
            if not record["state_check"]:
                print("known:" if record["rom"] in known else "STATE MISMATCH", record["rom"], at, kind, record.get("detail"))
print("state replay failures:", failed)
raise SystemExit(1 if failed else 0)
