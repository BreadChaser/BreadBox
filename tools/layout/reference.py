#!/usr/bin/env python3
"""Resolve the reference build the layout checks compare with, by content.
A record with `source_sha256` names its sources by checksum (source_id.py): they are taken from the commit of this repository
that has them. The older kind (0.9.0) names a public commit and the digest of its source archive."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import urllib.request

sys.path.insert(0, str(Path(__file__).resolve().parent))
import source_id

ROOT = Path(__file__).resolve().parents[2]
# The accepted reference: the checksum of its sources (the older kind: its public commit), and the digest of its whole record
# in baseline.json. Tools write both.
SOURCE = '2b6c38057a2a0ca8cee16b0b596ed58a5b4aed85c917e438e7ffc6c7639d8c3c'
RECORD = 'dafa60dae24cfefb413957a0dee3b9fd4744fb9352e834ffc626debdf23ab9d4'
ARM = Path(os.environ.get('DEVKITARM', '/opt/devkitpro/devkitARM')) / 'bin/arm-none-eabi-'


def identity(elf):
    # Debug paths may vary. Bind every loaded section, address, size and symbol;
    # executable changes and missing pins cannot hide in an otherwise valid ELF.
    # GNU nm uses locale collation for symbols sharing an address. Bind its
    # byte order explicitly; Docker and inherited host locales can differ.
    env = dict(os.environ, LC_ALL='C')
    rows = subprocess.check_output([sys.executable, '-I', str(ROOT / 'tools/build/elf-identity.py'), str(elf)], env=env, text=True)
    rows = '\n'.join(row for row in rows.splitlines() if not row.startswith(elf.stem + '.3dsx'))
    symbols = subprocess.check_output([str(ARM) + 'nm', '-n', '-S', str(elf)], env=env, text=True)
    return hashlib.sha256((rows + '\n' + symbols).encode()).hexdigest()


def verify(elf, meta):
    have = identity(elf)
    if have != meta['identity_sha256']:
        raise ValueError(f'{elf} is not the qualified public reference (identity {have}, want {meta["identity_sha256"]})')


def unpack(archive, target, wanted=lambda path: True):
    # The pinned SDK image predates tarfile's filter= API. Accept only regular
    # files/directories with safe relative names; never extract links/devices.
    with tarfile.open(archive) as tar:
        for entry in tar.getmembers():
            name = Path(entry.name)
            parts = name.parts
            if name.is_absolute() or '..' in parts or not (entry.isfile() or entry.isdir()):
                raise ValueError('unsafe public source archive member: ' + entry.name)
            if len(parts) < 2:
                continue
            entry.name = str(Path(*parts[1:]))
            if entry.isdir() or wanted(entry.name):
                tar.extract(entry, target)


def stamp(meta):
    """What the build writes where a commit stands: for sources named by content the start of their checksum."""
    return meta['source_sha256'][:40] if 'source_sha256' in meta else meta['commit']


def fetch(meta, archive):
    if 'source_sha256' in meta:
        lock = (ROOT / 'tools/build/toolchain.lock').read_text().splitlines()
        if f"image {meta['image']}" not in lock:
            raise ValueError(f"the reference was built with {meta['image']}, tools/build/toolchain.lock names another image")
        commit = source_id.commit_with(meta['source_sha256'])
        archive.write_bytes(source_id.git('archive', '--format=tar.gz', '--prefix=source/', commit))
        return
    if not archive.is_file():
        request = urllib.request.Request(meta['url'], headers={'User-Agent': 'BreadBox-layout-check'})
        with urllib.request.urlopen(request, timeout=60) as response, archive.open('wb') as dest:
            shutil.copyfileobj(response, dest)
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    if digest != meta['archive_sha256']:
        raise ValueError(f'public reference source archive has wrong digest {digest}')


def build_environment(meta, target):
    env = dict(os.environ)
    for key in ('BB_LAYOUT_CANDIDATE', 'RELEASE', 'BB_DEV_REMOTE', 'BB_NEW_GAME_FOLDERS', 'BB_OLDMODE', 'MAKEFLAGS', 'MFLAGS', 'MAKELEVEL', 'BB_EXPERIMENTAL_NES', 'BB_EXPERIMENTAL_GB', 'BB_EXPERIMENTAL_NDS', 'EXTRA_DEFS', 'VERSION', 'PICA_LAYOUT'):
        env.pop(key, None)
    # A ceiling excludes parent discovery only when Git starts below it. The
    # public recipe also runs git -C at the archive root, so explicitly select
    # its absent .git directory. This forces the pinned metadata fallback even
    # inside a real clone, and overrides any inherited repository selection.
    env.update(SOURCE_DATE_EPOCH=str(meta['source_date_epoch']), PSX3D_COMMIT=stamp(meta),
               PSX3D_DESCRIBE=stamp(meta)[:12], PYTHONDONTWRITEBYTECODE='1',
               GIT_DIR=str(target / '.git'), LC_ALL='C')
    return env


def require_build_root(meta, target):
    # Loaded assertion strings contain absolute __FILE__ paths, unlike debug
    # info. Rebuild at the qualified container path; prebuilt ELFs can move.
    if str(target) != meta['build_root']:
        raise ValueError('public reference build requires ' + meta['build_root']
                         + '; run the pinned container at the default cache path, or supply BREADBOX_BASELINE_ELF')


def resolve(meta):
    explicit = os.environ.get('BREADBOX_BASELINE_ELF')
    if explicit:
        elf = Path(explicit).expanduser().resolve()
        if not elf.is_file():
            raise ValueError(f'BREADBOX_BASELINE_ELF={elf} does not exist')
        verify(elf, meta)
        return elf
    out = Path(os.environ.get('LAYOUT_REFERENCE_OUT', ROOT / 'artifacts/layout-reference')).resolve()
    elf = out / 'ref' / meta['elf']
    if elf.is_file():
        verify(elf, meta)  # Tampering fails closed; never bless a cache's own hash.
        return elf
    if os.environ.get('BASELINE_BUILD_REFERENCE', '1') != '1':
        raise ValueError('accepted reference missing; enable BASELINE_BUILD_REFERENCE=1 or set BREADBOX_BASELINE_ELF')
    out.mkdir(parents=True, exist_ok=True)
    archive = out / 'source.tar.gz'
    fetch(meta, archive)
    target = out / 'ref'
    require_build_root(meta, target)
    if target.exists():
        shutil.rmtree(target)
    target.mkdir()
    # Sources named by content are built from the counted files alone: one the list forgets breaks the build here.
    unpack(archive, target, source_id.counted if 'source_sha256' in meta else lambda path: True)
    jobs = os.environ.get('BASELINE_JOBS', os.environ.get('BB_BUILD_JOBS', '3'))
    if not jobs.isdecimal() or int(jobs) < 1:
        raise ValueError('BASELINE_JOBS must be a positive integer')
    env = build_environment(meta, target)
    env['BB_BUILD_JOBS'] = jobs
    with (out / 'build.log').open('w') as log:
        result = subprocess.run(['make', '-j' + jobs], cwd=target, env=env, stdout=log, stderr=subprocess.STDOUT)
    if result.returncode:
        raise ValueError(f'public reference build failed; see {out / "build.log"}')
    verify(elf, meta)
    return elf


def main():
    try:
        if 'BASELINE_META' in os.environ and os.environ.get('BB_LAYOUT_TEST') != '1':
            raise ValueError('BASELINE_META requires BB_LAYOUT_TEST=1 (test-only override)')
        meta = json.loads(Path(os.environ.get('BASELINE_META', ROOT / 'tools/layout/baseline.json')).read_text())
        public = meta['public_reference']
        if (meta['build'] != 2650 or meta['commit'] != 'ffbe4132'
                or meta['commit_full'] != 'ffbe4132ae9099ef355b7db5703498f31def59a2'):
            raise ValueError('original build-2650 acceptance identity changed')
        by_commit = 'source_sha256' not in public
        if (meta['sha256'] != '84e79a1bea4043ce20bae23ea00d5ec50a1bb38f6a24f949326f2ea7334a7656'
                or by_commit and public['url'] != 'https://codeload.github.com/BreadChaser/BreadBox/tar.gz/' + public['commit']
                or public['commit' if by_commit else 'source_sha256'] != SOURCE):
            raise ValueError('reference acceptance/source identity changed')
        # Qualification binds the public tree to the retained exact technical
        # before/after decisions. Private human notes are not a runtime input.
        manifest = ROOT / 'tools/layout/accepted-2650.json'
        if hashlib.sha256(manifest.read_bytes()).hexdigest() != public['qualification_sha256']:
            raise ValueError('build-2650 qualification manifest identity changed')
        pins = public['frozen_names']
        if set(pins) != {'pinned-names.json', 'system-pinned-names.json'}:
            raise ValueError('public reference frozen pin identities missing')
        for name, digest in pins.items():
            if hashlib.sha256((manifest.parent / name).read_bytes()).hexdigest() != digest:
                raise ValueError('public reference frozen pin identity changed: ' + name)
        if hashlib.sha256(json.dumps(public, sort_keys=True).encode()).hexdigest() != RECORD:
            raise ValueError('reference acceptance/source identity changed')
        print(resolve(public))
    except (OSError, ValueError, KeyError, subprocess.CalledProcessError, tarfile.TarError) as error:
        sys.exit('baseline-check: ' + str(error))


if __name__ == '__main__':
    main()
