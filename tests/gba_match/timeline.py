#!/usr/bin/env python3
"""Summarize observable startup and input events without equating CPU states."""
import argparse
import csv
import json
from pathlib import Path


def image5(path):
    data = path.read_bytes().split(b'\n', 3)[3]
    if len(data) != 240*160*3:
        raise ValueError('Expected 240x160 RGB picture')
    return bytes(x >> 3 for x in data)


def summarize(directory):
    result = {}
    for side in ('gpsp', 'mgba'):
        path = directory/side/'io.csv'
        events = list(csv.DictReader(line for line in path.open() if not line.startswith('#')))
        writes = [x for x in events if x['write'] == '1']
        keys = [x for x in events if x['write'] == '0' and x['address'] == '0130'
                and x['value'] != '03ff']
        result[side] = {'first_write': writes[0] if writes else None,
                        'first_pressed_key': keys[0] if keys else None}
    common = sorted(set(p.name for p in (directory/'gpsp').glob('*.ppm')) &
                    set(p.name for p in (directory/'mgba').glob('*.ppm')))
    result['first_captured_rgb555_difference'] = next(
        (int(Path(n).stem) for n in common
         if image5(directory/'gpsp'/n) != image5(directory/'mgba'/n)), None)
    result['capture_frames'] = [int(Path(n).stem) for n in common]
    return result


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    args = parser.parse_args()
    print(json.dumps(summarize(args.directory), indent=2))
