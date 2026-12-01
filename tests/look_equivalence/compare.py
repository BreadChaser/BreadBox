"""Stop on the first differing production-controller observation.

Home uses the same vertical order in every look. Home's horizontal controls depend on the layout and are verified
by the host checks in tests/looks/check.c and tests/look_equivalence/home.c. Room glides to places, while the list looks
open Continue and Collection directly. The game list also differs: the Room's shelf runs left to right; in the list
looks' A-Z list Left / Right step letters, as L / R do. The list looks size their bar cells to their words (Room cells
are equal). Room shows seven rows on its sliding paper, so Room-to-list comparisons leave out card scroll geometry."""
from pathlib import Path
import json
import sys
root = Path(sys.argv[1])
LIST_ONLY = {'home', 'shelf'}


def without_theme_geometry(line):
    start = line.find('{"screen":')
    if start < 0:
        return line
    data, end = json.JSONDecoder().raw_decode(line[start:])
    if data.get('card') or data['screen'] in ('Save postcard', 'Load postcard'):
        data.pop('top')
        data.pop('targets')
    else:
        data['targets'] = [target for target in data['targets'] if target[0] >= 0]
    return line[:start] + json.dumps(data) + line[start + end:]


def compare(controller, base, look):
    expected = (root/f'{controller}-{base}.trace').read_text().splitlines()
    actual = (root/f'{controller}-{look}.trace').read_text().splitlines()
    if base == 'day':
        expected = [without_theme_geometry(line) for line in expected]
        actual = [without_theme_geometry(line) for line in actual]
    assert expected, controller
    for step in range(max(len(expected), len(actual))):
        a = expected[step] if step < len(expected) else '<ended>'
        b = actual[step] if step < len(actual) else '<ended>'
        if a != b:
            sys.exit(f'{controller}, {look}, first divergence at step {step}:\n{base}: {a}\n{look}: {b}')
    return len(expected)


for controller in ('home', 'settings', 'shelf', 'dialogs', 'pause', 'cards', 'welcome', 'share', 'ps1_pause', 'features', 'browser', 'settings_systems', 'ps1_slots'):
    pairs = [('psx3d', 'simple')] if controller in LIST_ONLY else [('day', 'psx3d'), ('day', 'simple')]
    n = 0
    for base, look in pairs:
        n = compare(controller, base, look)
    which = 'PSX3D and Simple' if controller in LIST_ONLY else 'three looks'
    print(f'PASS: {controller}: {n} observations, {which}, zero differences')
