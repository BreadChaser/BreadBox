#!/usr/bin/env python3
"""Regression checks for Step 4: per-config object directories, ccache wiring, and epoch invalidation."""
import importlib.util
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]


def eval_build_dir(sdk, extra_args):
    app = ROOT / 'build/3ds'
    recipe = '.PHONY: print-build\nprint-build:\n\t@echo $(BUILD)\n'
    out = subprocess.check_output(
        ['make', '-s', '-f', str(app / 'Makefile'), '-f', '-',
         f'TOPDIR={app}', f'DEVKITARM={sdk}', *extra_args, 'print-build'],
        input=recipe, cwd=sdk / 'build-breadbox', text=True,
    )
    return out.strip()


def main():
    with tempfile.TemporaryDirectory() as td:
        sdk = Path(td)
        (sdk / '3ds_rules').touch()
        (sdk / 'build-breadbox').mkdir()

        configs = {
            'default': [],
            'release': ['RELEASE=1'],
            'loose': ['BB_NEW_GAME_FOLDERS=0'],
            'gb_off': ['BB_EXPERIMENTAL_GB=0'],
            'nes_off': ['BB_EXPERIMENTAL_NES=0'],
            'fixtures': ['EXTRA_DEFS=-DBB_UI_FIXTURES'],
            'fixtures_loose': ['BB_NEW_GAME_FOLDERS=0', 'EXTRA_DEFS=-DBB_UI_FIXTURES'],
            'oldmode': ['BB_OLDMODE=1'],
            'poison': ['BB_HOME_IMAGE_POISON=1'],
        }
        dirs = {name: eval_build_dir(sdk, args) for name, args in configs.items()}
        assert len(set(dirs.values())) == len(configs), f'config collision: {dirs}'
        for name, d in dirs.items():
            assert d.startswith('build-breadbox-'), (name, d)

    # source-epoch.py must invalidate clip.o across every per-config object directory.
    spec = importlib.util.spec_from_file_location('source_epoch', ROOT / 'tools/build/source-epoch.py')
    epoch = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(epoch)
    with tempfile.TemporaryDirectory() as td:
        td = Path(td)
        targets = [
            td / 'core/frontend/main.o',
            td / 'build/3ds/build-breadbox/clip.o',
            td / 'build/3ds/build-breadbox-r1-f1-g1-n1-l1/clip.o',
            td / 'build/3ds/build-breadbox-r0-f1-g1-n1-l1/clip.o',
            td / 'build/3ds/build-breadbox-r1-f0-g1-n1-l1/clip.o',
        ]
        keep = td / 'build/3ds/build-breadbox-r0-f1-g1-n1-l1/unrelated.o'
        for p in [*targets, keep]:
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(b'obj')
        epoch.prepare(td, '100')
        assert all(not p.exists() for p in targets), [p for p in targets if p.exists()]
        assert keep.exists()

    # container.sh must preserve build_contract.py passenv prefix and wire ccache + reference ELF.
    container = (ROOT / 'tools/build/container.sh').read_text()
    assert 'for var in BB_BUILD_JOBS BASELINE_BUILD_REFERENCE BASELINE_JOBS HOST_TEST_JOBS' in container
    assert 'BB_CCACHE_DIR' in container and 'CCACHE_DIR' in container
    assert 'BREADBOX_BASELINE_ELF' in container

    print(f'build-objdirs per-config isolation, epoch invalidation, and ccache wiring PASS ({len(configs)} configs)')


if __name__ == '__main__':
    main()
