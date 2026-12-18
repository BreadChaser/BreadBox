#!/usr/bin/env python3
"""The shipped room passed the top-edge check, and the record is this room's.

tools/room/lamplight/topedge.py (NumPy: it runs inside the room build, which stops when it fails) draws the room from
every camera position and style and fails on a dark band or on the ceiling along the top of the picture: the
owner's "black bar" (the wall's last centimetres under a 2.6 m ceiling, in the ceiling's contact shadow, with a
one-pixel strip of ceiling beside it). The build also darkens the walls' top and requires its own check to fail.
Its per-view report stays in the build's folder; the bake's record (lightmap.json, next to the bake's sources) keeps
four numbers of it. Here, in plain Python: the record names the shipped room.bbr by its SHA-256 and the sources and
gates it was made with by their digest (tests/room/lightmap.py), all 114 views passed, the limits are the documented
ones, and the room's parameters that keep the top edge clean are still set (lights.json "room": the ceiling out of
Home's view, the walls' light held above 2.25 m).
"""
import hashlib
import json
import pathlib

root = pathlib.Path(__file__).resolve().parents[2]
tools = root / 'tools/room/lamplight'
sha = hashlib.sha256((root / 'assets/romfs/room/room.bbr').read_bytes()).hexdigest()
rec = json.loads((tools / 'lightmap.json').read_text())
assert rec['room'] == sha, 'lightmap.json is not the shipped room\'s: copy it from the build that made room.bbr'
t = rec['topedge']
lim = t['limits']
assert lim['top_rows'] >= 29 and lim['drop'] <= 0.12 and lim['width'] <= 0.45 and lim['run'] <= 12 and lim['look'] >= 30, 'the top-edge limits were loosened'
assert t['views'] >= 114 and t['failed'] == 0 and t['widest'] <= lim['width'], t
room = json.loads((tools / 'lights.json').read_text())['room']
assert room['ceiling'] >= 3.0 and 2.0 <= room['wall_hold'] <= 2.3, room
print('room top edge: %d views passed in the bake, widest dark row %d %% of the picture (limit %d %%)' % (t['views'], t['widest'] * 100, lim['width'] * 100))
