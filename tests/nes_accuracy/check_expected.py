#!/usr/bin/env python3
"""Compare a run_suite result file with the ROMs that must pass.

usage: check_expected.py RESULT.jsonl EXPECTED_PASS.txt
Exit 1 if a listed ROM does not pass. ROMs that pass but are not listed are
printed so the list can grow (use --write to rewrite the list from the result).
"""
import json
import pathlib
import sys

args = [a for a in sys.argv[1:] if a != "--write"]
if len(args) != 2:
    raise SystemExit("usage: check_expected.py RESULT.jsonl EXPECTED_PASS.txt [--write]")
verdicts = {}
hashes = {}   # picture hash of ROMs judged from their screen (no result bytes): the picture itself must not change
for line in pathlib.Path(args[0]).read_text().splitlines():
    if line.strip():
        record = json.loads(line)
        verdicts[record["rom"]] = record["verdict"]
        if not record.get("signature"):
            hashes[record["rom"]] = record.get("pixel_hash", "")
passing = sorted(rom for rom, verdict in verdicts.items() if verdict == "pass")
expected_file = pathlib.Path(args[1])
if "--write" in sys.argv:
    expected_file.write_text("".join(rom + (" " + hashes[rom] if rom in hashes else "") + "\n" for rom in passing))
    print(f"wrote {len(passing)} ROMs")
    raise SystemExit(0)
entries = [l.split() for l in expected_file.read_text().splitlines() if l.strip() and not l.startswith("#")]
expected = [e[0] for e in entries]
missing = [rom for rom in expected if verdicts.get(rom) != "pass"]
for entry in entries:
    if len(entry) > 1 and entry[0] not in missing and hashes.get(entry[0]) != entry[1]:
        print(f"PICTURE CHANGED {entry[0]}: {hashes.get(entry[0])} (was {entry[1]})")
        missing.append(entry[0])
extra = [rom for rom in passing if rom not in expected]
for rom in missing:
    print(f"REGRESSION {rom}: {verdicts.get(rom, 'not run')}")
for rom in extra:
    print(f"new pass, add to the list: {rom}")
print(f"{len(expected) - len(missing)}/{len(expected)} expected ROMs pass")
raise SystemExit(1 if missing else 0)
