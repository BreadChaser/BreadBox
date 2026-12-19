"""Stage the installed app's RomFS without changing the ordinary 3DSX inputs."""
from pathlib import Path
import shutil
import sys


def stage(rsf, build_dir, old_mode):
    text = rsf.read_text()
    root = '  RootPath: assets/romfs\n'
    if text.count(root) != 1:
        raise ValueError(f'{rsf}: missing unambiguous RomFS root')
    dest = build_dir / 'package-romfs'
    if dest.exists():
        shutil.rmtree(dest)
    shutil.copytree('assets/romfs', dest)
    shortcuts = dest / 'forwarder'
    shortcuts.mkdir(exist_ok=True)
    # Keep the executable identical for both Old builds. The receiver and the
    # installer need the requested limit independently of the current grant.
    mib = {'64MB': 64, '80MB': 80}[old_mode]
    (shortcuts / 'old-mib').write_bytes(bytes([mib]))
    for system in ('template', 'ps1', 'gba', 'gb', 'nes', 'snes'):
        name = f'{system}.cia'
        source = Path('build/3ds/forwarder') / name
        expected = bytes((3, 1, 0x34 if mib == 80 else 0x04, 0x30))
        if source.read_bytes()[0x3d0c:0x3d10] != expected:
            raise ValueError(f'{source}: wrong shortcut launch settings for {old_mode}')
        shutil.copyfile(source, shortcuts / name)
    (build_dir / 'package.rsf').write_text(text.replace(root, f'  RootPath: {dest}\n'))


if __name__ == '__main__':
    stage(Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3])
