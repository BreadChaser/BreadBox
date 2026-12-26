#!/usr/bin/env python3
"""Regression checks for conservative Tier 1 host suite selection (tools/build/ci.sh tier1).

Never reads the repository's git history so history-free release exports pass cleanly.
"""
import importlib.util
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[2]
DEPS_PATH = ROOT / 'tools/build/host-suite-deps.py'

spec = importlib.util.spec_from_file_location('host_suite_deps', DEPS_PATH)
deps = importlib.util.module_from_spec(spec)
spec.loader.exec_module(deps)

REQUIRED_MIGRATION_SUITES = frozenset({
    'sd-paths', 'ps1-save-move', 'psx3d-import', 'gba-legacy',
    'gba-move-settled', 'import_metadata_gba', 'gen-tx', 'save-safety',
    'save-service', 'save-slots', 'slot-map', 'save-convert',
    'gba-save-safety', 'gba-state-owner', 'setup-work', 'ps1-continue',
    'ps1-back', 'save-names', 'postcard-delete',
})


def main():
    order, results, tracked = deps.analyze_repo(ROOT)
    all_set = set(order)
    assert REQUIRED_MIGRATION_SUITES <= all_set, REQUIRED_MIGRATION_SUITES - all_set

    # 1. Docs-only diff still runs every always-on save-safety/migration suite and quick guard,
    #    and skips unrelated heavy emulator suites.
    sel, _, mode = deps.select_tier1(['docs/building.md'], order, results, tracked)
    assert mode == 'selective', mode
    assert deps.SAVE_SAFETY_SUITES <= set(sel), deps.SAVE_SAFETY_SUITES - set(sel)
    assert REQUIRED_MIGRATION_SUITES <= set(sel), REQUIRED_MIGRATION_SUITES - set(sel)
    assert (deps.QUICK_GUARD_SUITES & all_set) <= set(sel)
    assert 'gba-indexed' not in sel and 'nes-fuzz' not in sel

    # 2. Build/test-harness change conservatively selects ALL suites.
    for trigger in ('Makefile', 'build/3ds/Makefile', 'tools/build/host-tests.sh', 'tests/common/folder_profile.sh'):
        sel, _, mode = deps.select_tier1([trigger], order, results, tracked)
        assert set(sel) == all_set and mode.startswith('global-trigger:'), (trigger, mode, len(sel))

    # 3. Source/header changes select direct & transitive dependents (including $root paths,
    #    generated C templates in scripts, and bare local test sources).
    for changed, required in (
        ('include/breadbox/bb_text.h', 'bb-text'),
        ('systems/ps1/cheat_undo.c', 'ps1-cheat-undo'),
        ('app/ui/theme.c', 'theme-values'),
        ('platform/3ds/video_scanout.inc', 'boot-scanout'),
    ):
        sel, _, mode = deps.select_tier1([changed], order, results, tracked)
        assert mode == 'selective' and required in sel, (changed, required, mode, required in sel)

    # 4. Layout change selects layout suites.
    sel, _, mode = deps.select_tier1(['tools/layout/gap-budget.json'], order, results, tracked)
    for req in ('layout-budget', 'layout-compare', 'core-literals', 'build-contract', 'trunk-gate'):
        assert req in sel, (req, mode)

    # 5. Any unknown/unclaimed file outside docs/ falls back conservatively to ALL suites.
    for unknown in (
        'systems/unknown_new_sys/core_entry.c',
        'apps/breadbox/app.rsf',
        'assets/gfx/page_back_c01.t3s',
        'tools/fonts/build-bcfnt.sh',
    ):
        sel, _, mode = deps.select_tier1([unknown], order, results, tracked)
        assert set(sel) == all_set and mode.startswith('conservative-fallback:'), (unknown, mode, len(sel))

    # 6. CLI integration in a self-contained two-commit temp repo (zero dependency on repo git history).
    with tempfile.TemporaryDirectory() as td_str:
        td = Path(td_str)
        (td / 'tools/build').mkdir(parents=True)
        (td / 'docs').mkdir(parents=True)
        (td / 'tests/alpha').mkdir(parents=True)
        (td / 'app/ui').mkdir(parents=True)
        for rel in ('tools/build/ci.sh', 'tools/build/host-suite-deps.py', 'tools/build/host-profile-cc.sh'):
            shutil.copy2(ROOT / rel, td / rel)
        (td / 'tools/build/host-tests.sh').write_text(
            '#!/usr/bin/env bash\n'
            'run save-safety bash tests/alpha/run.sh\n'
            'run alpha       bash tests/alpha/run.sh\n'
        )
        (td / 'tests/alpha/run.sh').write_text('#!/usr/bin/env bash\ncc app/ui/sample.c -o "$TMPDIR/a"\n')
        (td / 'app/ui/sample.c').write_text('int main(void){return 0;}\n')
        (td / 'docs/note.md').write_text('v1\n')
        git_env = {'GIT_AUTHOR_NAME': 'Fixture', 'GIT_AUTHOR_EMAIL': 'fixture@example.invalid',
                   'GIT_COMMITTER_NAME': 'Fixture', 'GIT_COMMITTER_EMAIL': 'fixture@example.invalid'}
        subprocess.run(['git', 'init', '-q', str(td)], check=True)
        subprocess.run(['git', '-C', str(td), 'add', '.'], check=True)
        subprocess.run(['git', '-C', str(td), 'commit', '-q', '-m', 'base'], check=True, env=git_env)
        (td / 'docs/note.md').write_text('v2\n')
        subprocess.run(['git', '-C', str(td), 'add', 'docs/note.md'], check=True)
        subprocess.run(['git', '-C', str(td), 'commit', '-q', '-m', 'doc change'], check=True, env=git_env)

        out = subprocess.check_output(['bash', 'tools/build/ci.sh', 'tier1', 'HEAD~1..HEAD', '--list'],
                                      cwd=td, text=True)
        lines = [l for l in out.splitlines() if l.strip()]
        assert lines[0].startswith('# mode=selective '), lines[:3]
        listed = [l.split('\t', 1)[0] for l in lines[1:]]
        assert listed == ['save-safety'], listed

    print(f'tier1-select conservative dependency selector PASS ({len(order)} suites indexed)')


if __name__ == '__main__':
    main()
