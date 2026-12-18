#!/usr/bin/env python3
"""Run selected upstream accuracy suites without copying ROMs into results."""
import json
import hashlib
import os
import pathlib
import subprocess
import sys
import time
from rom_sets import selected
from screen_results import classify_screen, read_screen_text

if len(sys.argv) != 5:
    raise SystemExit("usage: run_suite.py RUNNER CORE.so ROM_ROOT RESULT.jsonl")
runner, core, root, result = map(pathlib.Path, sys.argv[1:])
roms=selected(root)
if not roms:
    raise SystemExit("selected test ROMs were not found")
result.parent.mkdir(parents=True, exist_ok=True)

with result.open("w") as out:
    for rom in roms:
        start = time.monotonic()
        max_frames=int(os.environ.get("NES_MAX_FRAMES","6000"))
        try:
            env=os.environ.copy()
            env["NES_RUNNER_NO_AUDIO_COUNT"]="1"
            if os.environ.get("NES_SAVE_FRAMES"):
                frames_dir=result.parent/"frames"
                frames_dir.mkdir(parents=True,exist_ok=True)
                key=hashlib.sha256(rom.relative_to(root).as_posix().encode()).hexdigest()[:16]
                frame_path=frames_dir/(key+".ppm")
                env["NES_RUNNER_FRAME"]=str(frame_path)
            run = subprocess.run([runner, core, rom, str(max_frames)], capture_output=True,
                                 text=True, timeout=120, check=False, env=env)
            record = json.loads(run.stdout.strip().splitlines()[-1])
            status = record["status"]
            if record["signature"] and status < 0x80:
                record["verdict"] = "pass" if status == 0 else "fail"
            elif record["signature"] and status == 0x80:
                record["verdict"] = "running"
            else:
                record["verdict"] = "no-status"
            if os.environ.get("NES_SAVE_FRAMES") and "frame_path" in locals() and frame_path.exists():
                record["screen_text"]=read_screen_text(frame_path)
                if record["verdict"]=="no-status":
                    record["verdict"]=classify_screen(
                        record["screen_text"],rom.relative_to(root).as_posix(),
                        record.get("pixel_hash"))
            record["exit"] = run.returncode
            record["stderr"] = run.stderr[-400:]
        except subprocess.TimeoutExpired:
            record = {"verdict":"timeout","frames":max_frames}
        except (ValueError, KeyError, IndexError) as exc:
            record = {"verdict":"runner-error","detail":str(exc)}
        record["rom"] = rom.relative_to(root).as_posix()
        if os.environ.get("NES_SAVE_FRAMES"):
            record["frame"] = frame_path.name
        record["max_frames"] = max_frames
        record["elapsed_s"] = round(time.monotonic()-start, 3)
        out.write(json.dumps(record, sort_keys=True)+"\n")
        print(f"{record['verdict']:10} {record['rom']} {record.get('status','-')} {record['elapsed_s']}s", flush=True)
