#!/usr/bin/env python3
"""One source for the version players see: the installed title number (app_version.c).

A test build shows its four-part version (0.9.4.18) everywhere a version is shown; a release shows three
parts (0.9.5), or its own fourth (the hotfix 0.9.6.1); the What's new card names the release it describes and, on a test build, does not present
itself as the installed version. Review: About/Credits, Updates, Share, Home and the folder picker used
the compile-time BB_VERSION while the log and the remote status showed the installed version."""
from pathlib import Path
import os
import re
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[2]
# Compile-time versions may only feed machine uses (cover cache keys, the HTTP user agent, a 3DSX's
# comparison with a CIA, a diagnostic settings dump, the dev remote's build id), never a label on screen.
allowed = {
    'app/services/covers_fetch.c': 2, 'app/services/update.c': 1, 'app/ui/covers.c': 1, 'app/services/share.c': 1,
    'systems/ps1/emu.c': 1, 'app/services/app_version.c': 4, 'app/ui/devcontrol.c': 1,
}
bad = []
for path in list((root / 'app').rglob('*.[ch]')) + list((root / 'app').rglob('*.inc')) + list((root / 'systems').rglob('*.c')):
    rel = str(path.relative_to(root))
    n = len(re.findall(r'\b(BB_VERSION|PSX3D_VERSION)\b', path.read_text(errors='replace')))
    if n and n != allowed.get(rel):
        bad.append(f'{rel}: {n} compile-time version use(s)')
assert not bad, 'labels must use bb_app_version():\n' + '\n'.join(bad)
whatsnew = (root / 'app/ui/whatsnew_seen.c').read_text()   # the heading as drawn is checked in look_equivalence/cards.c
assert 'bb_app_test_build()?"Coming in %s":"What\'s new in %s"' in whatsnew

with tempfile.TemporaryDirectory(dir=os.environ.get('TMPDIR')) as tmp:
    main = Path(tmp) / 'main.c'
    # What the first frame at startup shows, the What's new decision (which retries at once), then the label
    # after a second of redraws.
    main.write_text('#include "app_version.h"\n#include <stdio.h>\nint main(void){'
                    'printf("%s %d|",bb_app_version(),bb_app_test_build());printf("%d|",bb_app_release_state());'
                    'for(int i=0;i<400;i++)bb_app_version();printf("%s %d %s\\n",bb_app_version(),bb_app_test_build(),bb_app_version_tag());printf("%u\\n",bb_app_data_version());return 0;}\n')
    exe = Path(tmp) / 'v'
    subprocess.run(['cc', '-std=gnu11', '-Wall', '-Werror', f'-I{root}/include/breadbox', str(main),
                    str(root / 'app/services/app_version.c'), '-o', str(exe)], check=True)
    # A failed lookup never shows the release label of BB_VERSION: the test label, retried.
    # Home puts "v" before a version number only: never "vtest build".
    for title, want in (('25697', '0.9.4.18 1|0|0.9.4.18 1 v0.9.4.18'), ('25743', '0.9.5 0|0|0.9.5 0 v0.9.5'),
                        ('25807', '0.9.6 0|0|0.9.6 0 v0.9.6'),
                        ('25744', '0.9.5.1 1|0|0.9.5.1 1 v0.9.5.1'), ('25808', '0.9.6.1 0|1|0.9.6.1 0 v0.9.6.1'), ('25809', '0.9.6.2 1|0|0.9.6.2 1 v0.9.6.2'), ('25679', '0.9.4 0|0|0.9.4 0 v0.9.4'),
                        ('16790', '16790 1|0|16790 1 v16790'), ('none', '0.9.6.1 0|0|0.9.6.1 0 v0.9.6.1'),
                        ('fail', 'test build 1|-1|test build 1 test build'), ('fail1:25697', 'test build 1|0|0.9.4.18 1 v0.9.4.18'),
                        ('fail1:25808', 'test build 1|1|0.9.6.1 0 v0.9.6.1')):
        got = subprocess.run([str(exe)], env=dict(os.environ, BB_TEST_TITLE_VERSION=title),
                             capture_output=True, text=True, check=True).stdout.strip()
        label, number = got.splitlines()
        expected = {'none': 25808, 'fail': 0}.get(title)
        if expected is None:
            expected = int(title.rsplit(':', 1)[-1])
        assert (label, int(number)) == (want, expected), (title, got, want)
print('one version source: test builds four parts, releases three or a hotfix\'s own four, What\'s new names the coming release PASS')
