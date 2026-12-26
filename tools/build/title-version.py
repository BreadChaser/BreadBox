#!/usr/bin/env python3
"""BreadBox title-version contract, portable header generator and packed TMD checks."""
import argparse
from pathlib import Path
import re
import struct
import sys


def parse(version):
    match = re.fullmatch(r'(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)', version)
    if not match:
        raise ValueError('BB_VERSION must be major.minor.patch (nonnegative decimal integers)')
    return tuple(map(int, match.groups()))


# THE TITLE-NUMBER CONTRACT (the one place it is decided)
#
# A release's CIA title version comes from its three-part version. Test builds carry a fourth number that
# counts up under the LAST release: test build N after release R installs as title R + N and shows R.N
# (0.9.4.18 = 25697). Every release is a fixed step above the previous one so its test builds fit below the
# next release, and the next release installs over all of them:
#   - 0.9.0 .. 0.9.4 (published 16 apart): 25615, 25631, 25647, 25663, 25679; their test builds 1..15.
#   - from 0.9.4 on, each patch release is STEP = 64 above the previous: 0.9.5 = 25743, 0.9.6 = 25807, ...
#     test builds 1..63. The 0.9 line holds 0.9.5 .. 0.9.18 (0.9.18's tests end at 26638, below 0.10.0).
#   - a minor bump starts at its fixed anchor (BASE + 16*major + minor) * 1024 + 15 (0.10.0 = 26639) and holds
#     x.y.0 .. x.y.15, 64 apart (16 * 64 = 1024: the next minor's anchor); a major bump starts at x.0.0
#     (1.0.0 = 32783). Range: 0.9.0 to 2.15.14 (2.15.15's tests would pass 65535).
# Strictly increasing everywhere: every release > all earlier releases and their test builds; the updater
# installs only a larger number (update_model.c bb_update_newer). Numbers below 0.9.0 are the private
# builds from before public numbering (the Old 3DS's 16xxx series) and show as "test build N".
BASE = 16
STEP = 64
# What the tree declares as published (append a version only after it is public). Test builds number
# strictly between the last one and the next release, so a test install can never block an update.
PUBLISHED = ('0.9.0', '0.9.1', '0.9.2', '0.9.3', '0.9.4', '0.9.5', '0.9.6')
# Hotfix releases: a fourth part H takes the number H above its patch release (0.9.6.1 = 25808), which is then a
# release number and never a test number. Listed here before the first build of the hotfix, and never removed.
HOTFIXES = ('0.9.6.1',)
LEGACY_STEP = 16
LAST_LEGACY = (0, 9, 4)


def _anchor(major, minor):
    if minor > 15:
        raise ValueError('minor must be 0..15: minor 16 aliases the next major')
    if BASE + 16 * major + minor > 63:
        raise ValueError(f'{BASE} + 16*major + minor exceeds the 6-bit CIA major field (max 63): 2.15.x is the last')
    return (BASE + 16 * major + minor) * 1024 + 15


def _room(major, minor, patch):
    """How many test builds fit under this release (below the next release)."""
    return LEGACY_STEP - 1 if (major, minor) == (0, 9) and patch < 4 else STEP - 1


def encode(version):
    """The CIA title version of a release (see the contract above)."""
    if version in HOTFIXES:
        base, number = version.rsplit('.', 1)
        if not 1 <= int(number) <= _room(*parse(base)):
            raise ValueError(f'hotfix {version} does not fit below the release after {base}')
        return encode(base) + int(number)
    major, minor, patch = parse(version)
    anchor = _anchor(major, minor)
    if (major, minor) == (0, 9) and patch <= 4:
        title = anchor + LEGACY_STEP * patch
    elif (major, minor) == (0, 9):
        title = anchor + LEGACY_STEP * 4 + STEP * (patch - 4)
    else:
        title = anchor + STEP * patch
    if title + _room(major, minor, patch) >= anchor + 1024 or title + _room(major, minor, patch) > 65535:
        raise ValueError(f'{version} does not fit before the next minor version: bump minor')
    return title


def patch_release(version):
    """The three-part release a hotfix belongs to; any other version unchanged."""
    return version.rsplit('.', 1)[0] if version in HOTFIXES else version


def next_release(version):
    """The patch release number after `version` (next patch, else next minor, else next major)."""
    major, minor, patch = parse(patch_release(version))
    for candidate in (f'{major}.{minor}.{patch + 1}', f'{major}.{minor + 1}.0', f'{major + 1}.0.0'):
        try:
            return encode(candidate)
        except ValueError:
            continue
    raise ValueError(f'{version} is the last representable release: no later release could install over a '
                     'test build after it, so test builds after it are refused')


def test_title(version, n):
    """Test build n under release `version` (shown as version.n). Refuses to reach the next release."""
    base = patch_release(version)
    next_release(version)
    room = _room(*parse(base)) - (encode(version) - encode(base))
    if not 1 <= n <= room:
        raise ValueError(f'test build {version}.{n}: test builds under {version} are 1..{room}; the next number is '
                         f'the next release\'s ({encode(version) + room + 1}). Cut a release (bump the version) '
                         f'before packaging more test builds, or widen STEP for the next line')
    value = encode(version) + n
    if text(value) in HOTFIXES:
        raise ValueError(f'{value} is the hotfix release {text(value)}, never a test build')
    return value


def decode(value):
    """(major, minor, patch, n) for a release (n = 0) or test build n; None below 0.9.0 or out of range."""
    value = counter(str(value))
    first = encode('0.9.0')
    if value < first:
        return None
    line = (value - 15) >> 10
    major, minor = divmod(line - BASE, 16)
    offset = value - (line * 1024 + 15)
    if (major, minor) == (0, 9) and offset < LEGACY_STEP * 4:
        patch, n = divmod(offset, LEGACY_STEP)
    elif (major, minor) == (0, 9):
        step, n = divmod(offset - LEGACY_STEP * 4, STEP)
        patch = 4 + step
    else:
        patch, n = divmod(offset, STEP)
    try:
        if encode(f'{major}.{minor}.{patch}') + n != value:
            return None
    except ValueError:
        return None
    return major, minor, patch, n


def text(value):
    """What players see: 'major.minor.patch' for a release, 'major.minor.patch.N' for a test build."""
    decoded = decode(value)
    if decoded is None:
        return f'test build {value}'
    major, minor, patch, n = decoded
    return f'{major}.{minor}.{patch}' + (f'.{n}' if n else '')


def is_release(value):
    """Is this title number a release (a patch release or a listed hotfix)?"""
    decoded = decode(value)
    return decoded is not None and (decoded[3] == 0 or text(value) in HOTFIXES)


def portable_header():
    return f"""/* Generated by tools/build/title-version.py header; do not edit. The contract is written there. */
#ifndef BB_TITLE_VERSION_H
#define BB_TITLE_VERSION_H
#include <stddef.h>
#include <stdio.h>
#define BB_TITLE_VERSION_INVALID 65536u
#define BB_TITLE_VERSION_BASE {BASE}u
#define BB_TITLE_VERSION_STEP {STEP}u
#define BB_TITLE_VERSION_LEGACY_STEP {LEGACY_STEP}u
#define BB_TITLE_VERSION_FIRST_RELEASE {encode('0.9.0')}u
/* On the 3DS the helpers are cold code: callers in the pinned frontend layout do not grow. */
#ifdef __3DS__
#include "cold_code.h"
#define BB_TITLE_VERSION_FN static PSX3D_COLD __attribute__((unused))
#else
#define BB_TITLE_VERSION_FN static inline
#endif

BB_TITLE_VERSION_FN unsigned bb_title_version_room(unsigned major, unsigned minor, unsigned patch)
{{
    return major == 0u && minor == 9u && patch < 4u ? BB_TITLE_VERSION_LEGACY_STEP - 1u : BB_TITLE_VERSION_STEP - 1u;
}}

/* A release's title version; BB_TITLE_VERSION_INVALID outside the contract. */
BB_TITLE_VERSION_FN unsigned bb_title_version_encode(unsigned major, unsigned minor, unsigned patch)
{{
    unsigned anchor, title;
    if (major > 2u || minor > 15u || patch > 63u || BB_TITLE_VERSION_BASE + 16u * major + minor > 63u)
        return BB_TITLE_VERSION_INVALID;
    anchor = (BB_TITLE_VERSION_BASE + 16u * major + minor) * 1024u + 15u;
    if (major == 0u && minor == 9u && patch <= 4u)
        title = anchor + BB_TITLE_VERSION_LEGACY_STEP * patch;
    else if (major == 0u && minor == 9u)
        title = anchor + BB_TITLE_VERSION_LEGACY_STEP * 4u + BB_TITLE_VERSION_STEP * (patch - 4u);
    else
        title = anchor + BB_TITLE_VERSION_STEP * patch;
    if (title + bb_title_version_room(major, minor, patch) >= anchor + 1024u ||
        title + bb_title_version_room(major, minor, patch) > 65535u)
        return BB_TITLE_VERSION_INVALID;
    return title;
}}

/* Release (*test = 0) or test build *test under that release. Returns 0 below 0.9.0 or
   out of range and leaves the outputs untouched. */
BB_TITLE_VERSION_FN int bb_title_version_decode(unsigned value, unsigned *major, unsigned *minor, unsigned *patch,
                                          unsigned *test)
{{
    unsigned line, ma, mi, p, n, offset;
    if (value > 65535u || value < BB_TITLE_VERSION_FIRST_RELEASE)
        return 0;
    line = (value - 15u) >> 10;
    ma = (line - BB_TITLE_VERSION_BASE) / 16u;
    mi = (line - BB_TITLE_VERSION_BASE) % 16u;
    offset = value - (line * 1024u + 15u);
    if (ma == 0u && mi == 9u && offset < BB_TITLE_VERSION_LEGACY_STEP * 4u) {{
        p = offset / BB_TITLE_VERSION_LEGACY_STEP;
        n = offset % BB_TITLE_VERSION_LEGACY_STEP;
    }} else if (ma == 0u && mi == 9u) {{
        p = 4u + (offset - BB_TITLE_VERSION_LEGACY_STEP * 4u) / BB_TITLE_VERSION_STEP;
        n = (offset - BB_TITLE_VERSION_LEGACY_STEP * 4u) % BB_TITLE_VERSION_STEP;
    }} else {{
        p = offset / BB_TITLE_VERSION_STEP;
        n = offset % BB_TITLE_VERSION_STEP;
    }}
    if (bb_title_version_encode(ma, mi, p) == BB_TITLE_VERSION_INVALID || bb_title_version_encode(ma, mi, p) + n != value)
        return 0;
    *major = ma;
    *minor = mi;
    *patch = p;
    *test = n;
    return 1;
}}

/* What players see: "major.minor.patch" for a release, "major.minor.patch.N" for test build N,
   "test build N" for the private builds from before 0.9.0. */
BB_TITLE_VERSION_FN const char *bb_title_version_text(char *out, size_t size, unsigned value)
{{
    unsigned major, minor, patch, test;
    if (!bb_title_version_decode(value, &major, &minor, &patch, &test))
        snprintf(out, size, "test build %u", value);
    else if (test)
        snprintf(out, size, "%u.%u.%u.%u", major, minor, patch, test);
    else
        snprintf(out, size, "%u.%u.%u", major, minor, patch);
    return out;
}}
#endif
"""


def encode_psx3d(version):
    """PSX3D's released 0.x mapping (frozen at v0.5.2; another title ID): (major*16+minor)*1024 + patch+3."""
    major, minor, patch = parse(version)
    if minor > 15:
        raise ValueError('minor must be 0..15: minor 16 aliases the next major')
    if patch > 12:
        raise ValueError('patch must be 0..12: patch+3 must fit the 4-bit CIA micro field; bump minor')
    if major * 16 + minor > 63:
        raise ValueError('major*16+minor exceeds the 6-bit CIA major field (max 63)')
    return (major * 16 + minor) * 1024 + patch + 3


def check_release(version, value):
    """A release CIA: exactly its version's release number, never older than the last published release.
    The published release itself stays buildable (the tree still says 0.9.5 right after 0.9.5 ships)."""
    release = encode(version)
    if value != release:
        raise ValueError(f'a release CIA must use {release} ({version}), not {value} ({text(value)}): '
                         'test numbers are never released')
    if release < encode(PUBLISHED[-1]):
        raise ValueError(f'{version} is older than the last published release {PUBLISHED[-1]}')


def test_floor():
    """The lowest test number: the first one above the last published release."""
    return encode(PUBLISHED[-1]) + 1


def check_test(value):
    """A test-build number: any number above the last published release that is not a release number, up to
    65422 (2.15.13.63: test builds under the last representable release 2.15.14 are refused) (owner, 2026-11-20;
    25809 is 0.9.6.2). Only test consoles (the Old,
    white) take them, so a console there is not offered the releases at or below its number: it only takes a
    real release CIA after an FBI delete. The black New never takes a test build."""
    decoded = decode(value)
    if decoded is None or is_release(value):
        raise ValueError(f'{value} is not a test-build number ({text(value)}): a release number '
                         '(0.9.5 = 25743, 0.9.6 = 25807, ...) is never a test number; test CIAs use release + N, N >= 1 '
                         '(tools/build/title-version.py next-test)')
    if counter(str(value)) < test_floor():
        raise ValueError(f'{value} is {text(value)}: test numbers start at {test_floor()}, above the last '
                         f'published release {PUBLISHED[-1]}')
    test_title('.'.join(map(str, decoded[:3])), decoded[3])
    return decoded


def next_test(current):
    """The next shared console test number after `current` (the last one used, or a release): the next number,
    stepping over every release number."""
    if decode(current) is None:
        raise ValueError(f'{current} is not under a release; start at the latest release + 1')
    following = current + 1
    while is_release(following):
        following += 1
    check_test(str(following))
    return following


def first_test_from(value):
    """The first test number at or after `value` that is still usable: never below the last published
    release's first test number, never a release number. A shared counter left behind by a new release (or
    sitting on a release number) moves up instead of stranding."""
    value = max(value, test_floor())
    while is_release(value):
        value += 1
    check_test(str(value))
    return value


def header_version(path):
    matches = re.findall(r'^#define\s+BB_VERSION\s+"([^"\n]+)"', Path(path).read_text(), re.M)
    if len(matches) != 1:
        raise ValueError('expected exactly one BB_VERSION in ' + str(path))
    return matches[0]


def counter(value):
    if not re.fullmatch(r'0|[1-9][0-9]*', value) or not 0 <= int(value) <= 65535:
        raise ValueError('VERSION must be an integer in 0..65535; refusing title-version truncation')
    return int(value)


def cia_version(path, title_id=None):
    # CIA sections are 64-byte aligned. Parse the signed TMD, not makerom stdout.
    align = lambda n: (n + 63) & ~63
    with Path(path).open('rb') as f:
        header = f.read(32)
        if len(header) != 32:
            raise ValueError('truncated CIA header')
        size, kind, version, cert, ticket, tmd_size = struct.unpack_from('<IHHIII', header)
        if size < 32 or size > 0x100000 or kind != 0 or version != 0:
            raise ValueError('unsupported CIA header')
        tmd = align(size) + align(cert) + align(ticket)
        f.seek(tmd)
        sig = f.read(4)
        if len(sig) != 4:
            raise ValueError('missing TMD signature')
        sig_size = {0x10000: 0x240, 0x10001: 0x140, 0x10002: 0x80,
                    0x10003: 0x240, 0x10004: 0x140, 0x10005: 0x80}.get(int.from_bytes(sig, 'big'))
        if sig_size is None or tmd_size < sig_size + 0x9e:
            raise ValueError('invalid/truncated TMD')
        if title_id is not None:
            f.seek(tmd + sig_size + 0x4c)
            actual_id = int.from_bytes(f.read(8), 'big')
            if actual_id != title_id:
                raise ValueError(f'TMD title ID {actual_id:016X} != expected {title_id:016X}')
        f.seek(tmd + sig_size + 0x9c)
        raw = f.read(2)
        if len(raw) != 2:
            raise ValueError('truncated TMD title version')
        return int.from_bytes(raw, 'big')


def main():
    p = argparse.ArgumentParser(description=__doc__)
    sub = p.add_subparsers(dest='command', required=True)
    h = sub.add_parser('header'); h.add_argument('--check', action='store_true')
    e = sub.add_parser('encode'); e.add_argument('header')
    c = sub.add_parser('check', help='a CIA title for this source: its release number or a test number')
    c.add_argument('header'); c.add_argument('value')
    r = sub.add_parser('check-release', help='only the release number of this source')
    r.add_argument('header'); r.add_argument('value')
    t = sub.add_parser('check-test', help='only a test-build number (refuses release numbers)'); t.add_argument('value')
    rn = sub.add_parser('release-number', help='the exact release title number of VERSION'); rn.add_argument('version')
    f = sub.add_parser('first-test-from', help='the first usable test number at or after VALUE'); f.add_argument('value')
    n = sub.add_parser('next-test', help='the test number after VALUE (steps over release numbers)')
    n.add_argument('value')
    x = sub.add_parser('text', help="the version players see for VALUE"); x.add_argument('value')
    v = sub.add_parser('verify-cia'); v.add_argument('cia'); v.add_argument('value'); v.add_argument('--title-id', type=lambda s: int(s, 16))
    a = p.parse_args()
    try:
        if a.command == 'header':
            path = Path(__file__).resolve().parents[2] / 'include/breadbox/title_version.h'
            if a.check:
                if path.read_text() != portable_header():
                    raise ValueError('generated include/breadbox/title_version.h is stale; run tools/build/title-version.py header')
            else:
                path.write_text(portable_header())
        elif a.command == 'encode':
            print(encode(header_version(a.header)))
        elif a.command == 'check':
            # VERSION empty: the release number of BB_VERSION. VERSION=N: a test build.
            if a.value:
                check_test(a.value)
            else:
                check_release(header_version(a.header), encode(header_version(a.header)))
        elif a.command == 'check-release':
            check_release(header_version(a.header), counter(a.value))
        elif a.command == 'check-test':
            check_test(a.value)
        elif a.command == 'release-number':
            print(encode(a.version))
        elif a.command == 'first-test-from':
            print(first_test_from(counter(a.value)))
        elif a.command == 'next-test':
            print(next_test(counter(a.value)))
        elif a.command == 'text':
            print(text(a.value))
        else:
            want = counter(a.value)
            actual = cia_version(a.cia, a.title_id)
            if actual != want:
                raise ValueError(f'makerom wrote title version {actual}, requested {want}. '
                                 'The stock makerom drops bits 4..9 (e.g. 5136 becomes 5120); '
                                 'use the pinned tool with tools/build/makerom-version-fix.patch')
            print(f'CIA title version verified: {actual}')
    except (OSError, ValueError, struct.error) as error:
        sys.exit('CIA version error: ' + str(error))

if __name__ == '__main__':
    main()
