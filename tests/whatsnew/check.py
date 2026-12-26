#!/usr/bin/env python3
"""Exercise extraction, its compiled C output and the production startup code."""
import importlib.util
import json
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('changelog', root / 'tools/build/changelog.py')
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)
extract = module.release_text
assert extract('## v1.2.3\n\n- One.\n- Two.\n\n## v1.2.30\n- Other.', '1.2.3') == 'One.\nTwo.'
assert extract('## v1.2.30\n- Other.', '1.2.3') == ''
assert extract('## v1.2.3\n\n## v1.2.2\n- Old.', '1.2.3') == ''
assert extract('## 1.2.3 (beta)\r\n- "Quoted" \\ path.\r\n', '1.2.3') == '"Quoted" \\ path.'
with tempfile.TemporaryDirectory() as package:
    package = Path(package)
    rules = (root/'build/3ds/Makefile').read_text().splitlines()
    dependency = next(line for line in rules if line.startswith('$(OUTPUT).3dsx'))
    makefile = package/'Makefile'
    makefile.write_text('OUTPUT := BreadBox\nTOPDIR := .\nGFXBUILD := gfx\n' +
                        dependency + '\n\t@touch $@\n')
    (package/'BreadBox.elf').touch()
    missing = subprocess.run(['make', 'BreadBox.3dsx'], cwd=package, capture_output=True, text=True)
    assert missing.returncode and 'whatsnew.txt' in missing.stderr, missing
    (package/'gfx').mkdir()
    (package/'gfx/whatsnew.txt').write_text('One highlight.')
    subprocess.run(['make', 'BreadBox.3dsx'], cwd=package, check=True)
with tempfile.TemporaryDirectory() as tmp:
    tmp = Path(tmp)
    header = tmp / 'whatsnew_text.h'
    asset = tmp / 'romfs:/gfx/whatsnew.txt'
    subprocess.run(['python3', str(root/'tools/build/changelog.py'), str(root/'CHANGELOG.md'),
                    str(root/'apps/breadbox/version.h'), str(header), '--asset', str(asset)], check=True)
    highlights = [f'Highlight {i}' for i in range(1, 65)]
    long_changelog = '## v1.2.3\n' + '\n'.join('- ' + item for item in highlights)
    long_header, long_text = module.generate(long_changelog, '#define BB_VERSION "1.2.3"')
    assert '#define BB_CHANGELOG_HAS_HIGHLIGHTS 1' in long_header
    assert 'Highlight' not in long_header
    (tmp/'long-notes.txt').write_text(long_text)
    probe = tmp / 'probe.c'
    probe.write_text('#include <stdio.h>\n#include <string.h>\n#include "apps/breadbox/version.h"\n#include "whatsnew_text.h"\nint main(void){if(strcmp(BB_VERSION,BB_CHANGELOG_VERSION)||!BB_CHANGELOG_HAS_HIGHLIGHTS)return 1;puts(BB_CHANGELOG_VERSION);}\n')
    subprocess.run(['cc', '-Wall', '-Wextra', '-Werror', '-I'+str(root), str(probe), '-o', str(tmp/'probe')], check=True)
    version = subprocess.check_output([str(tmp/'probe')], text=True).strip()
    text = asset.read_text()
    release_number = int(subprocess.check_output(['python3', str(root/'tools/build/title-version.py'), 'release-number', version], text=True))
    entry = (root/'CHANGELOG.md').read_text().split('## v'+version+' ', 1)[1].split('\n',1)[1].lstrip()
    expected = '\n'.join(line[2:] for line in entry.split('\n\n',1)[0].splitlines())
    assert text == expected
    subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    '-I'+str(tmp), '-I'+str(root/'tests/app/host'), '-I'+str(root/'app/ui'),
                    '-I'+str(root/'include/breadbox'), '-I'+str(root/'platform/3ds'),
                    str(root/'tests/whatsnew/check.c'), str(root/'app/ui/whatsnew.c'), str(root/'app/ui/whatsnew_seen.c'),
                    str(root/'app/ui/whatsnew_model.c'), str(root/'app/services/app_version.c'), '-Wl,--wrap=opendir', '-o', str(tmp/'check')], check=True)
    subprocess.run([str(tmp/'check')], cwd=tmp, check=True)
    import os
    # One SD card through several app starts: the release's seen value and a test or .3dsx
    # build's are kept apart, and a failed title lookup decides and writes nothing.
    def boot(seen, title=None):
        env = dict(os.environ)
        env.pop('BB_TEST_TITLE_VERSION', None)
        if title:
            env['BB_TEST_TITLE_VERSION'] = title
        out = subprocess.run([str(tmp/'check'), 'boot', seen], cwd=tmp, check=True, capture_output=True,
                             text=True, env=env).stdout.splitlines()
        return out[0], out[1] == '1', int(out[2])
    fresh, shown, writes = boot('<fresh>')
    assert fresh == version and shown and writes == 1, (fresh, shown, writes)
    again, shown, writes = boot(fresh)
    assert again == fresh and not shown and writes == 0, (again, shown, writes)
    seen, shown, _ = boot('0.9.4')                       # the release after 0.9.4: its card
    assert seen == version and shown, (seen, shown)
    for other in ('none', '25697', '25744', '25809'):    # a .3dsx, 0.9.4.N, 0.9.5.N and 0.9.6.N test CIAs
        later, shown, _ = boot(seen, other)
        assert shown and later.startswith(version + '|') and later != seen, (other, later)
        back, shown, writes = boot(later)                # the release again: its notice stays seen
        assert back == later and not shown and writes == 0, (other, back, shown)
        again, shown, writes = boot(later, other)        # the same build again: seen once
        assert again == later and not shown and writes == 0, (other, again)
    for title in ('fail',):                              # a failed lookup: nothing decided, nothing written
        after, shown, writes = boot(seen, title)
        assert after == seen and not shown and writes == 0, (title, after, shown, writes)
    after, shown, _ = boot('0.9.4', 'fail1:' + str(release_number))  # the retry at Home decides it
    assert after == version and shown, (after, shown)
    fonts = json.loads((root/'tests/ui_fit/card_font.json').read_text())['fonts']
    (tmp/'card_advance.h').write_text('static const float advance[][128]={' +
        ','.join('{' + ','.join(f'[{ord(c)}]={value}' for c, value in advances.items()) + '}'
                 for advances in fonts.values()) + '};\n')
    subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
                    '-Wno-misleading-indentation', '-fsanitize=address,undefined', '-ffunction-sections',
                    '-fdata-sections', '-Wl,--gc-sections', '-I'+str(tmp), '-I'+str(root/'tests/app/host'),
                    '-I'+str(root/'app/ui'), '-I'+str(root/'include/breadbox'), '-I'+str(root/'platform/3ds'),
                    '-I'+str(root/'core/deps/libretro-common/include'), str(root/'tests/whatsnew/ui.c'),
                    str(root/'app/ui/whatsnew_asset.c'), str(root/'app/ui/card_scroll.c'),
                    str(root/'app/ui/ui_card_slide.c'), '-lm', '-o', str(tmp/'ui')], check=True)
    subprocess.run([str(tmp/'ui')], cwd=tmp, check=True)
    subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-include', 'stddef.h',
                    '-I'+str(root/'tests/app/host'), '-I'+str(root/'include/breadbox'),
                    '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections',
                    str(root/'tests/whatsnew/notice.c'), str(root/'app/ui/notice_bar.c'), '-lm',
                    '-o', str(tmp/'notice')], check=True)
    subprocess.run([str(tmp/'notice')], check=True)
assert extract('## v1.2.3\n\n- Short.\n\n### Details\n- Long prose.', '1.2.3') == 'Short.'
try:
    extract('## v1.2.3\n- ' + 'W'*50, '1.2.3')
except ValueError as error:
    assert '1.2.3' in str(error)
else:
    raise AssertionError('Overwide highlight was accepted')
print('Compiled changelog highlights and one-line fit: PASS')
