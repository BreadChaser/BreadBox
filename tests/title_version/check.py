#!/usr/bin/env python3
"""Protect CIA field boundaries and catch makerom's version macro collision."""
import importlib.util
from pathlib import Path
import struct
import subprocess
import os
import re
import tempfile
import sys
sys.dont_write_bytecode = True
import unittest

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('title_version', ROOT / 'tools/build/title-version.py')
v = importlib.util.module_from_spec(spec)
spec.loader.exec_module(v)


class Versions(unittest.TestCase):
    def test_psx3d_released_mapping(self):
        # PSX3D's released titles (another title ID, frozen at 0.5.2) keep their numbers.
        for version, counter in [('0.1.0', 1027), ('0.3.1', 3076), ('0.4.1', 4100), ('0.5.0', 5123),
                                 ('0.5.2', 5125), ('0.5.12', 5135)]:
            self.assertEqual(v.encode_psx3d(version), counter)
        for version in ['0.5.13', '0.16.0', '4.0.0']:
            with self.assertRaises(ValueError):
                v.encode_psx3d(version)

    def test_breadbox_mapping(self):
        # Published releases keep their numbers; from 0.9.4 on releases are STEP (64) apart.
        for version, counter in [('0.9.0', 25615), ('0.9.1', 25631), ('0.9.2', 25647), ('0.9.3', 25663), ('0.9.4', 25679),
                                 ('0.9.5', 25743), ('0.9.6', 25807), ('0.9.18', 26575), ('0.10.0', 26639),
                                 ('0.10.15', 27599), ('1.0.0', 32783), ('1.0.1', 32847), ('2.15.14', 65423)]:
            self.assertEqual(v.encode(version), counter)
        # The first public release installs over every previous development CIA (all 16xxx,
        # the highest 16641 at the 0.9.0 release) and the header's version is the one packaged.
        self.assertGreater(v.encode('0.9.0'), 16641 + 1000)
        # The tree builds the last published release or the next one (derived: stays true after each release).
        source = v.encode(v.header_version(ROOT / 'apps/breadbox/version.h'))
        self.assertIn(source, (v.encode(v.PUBLISHED[-1]), v.next_release(v.PUBLISHED[-1]), *map(v.encode, v.HOTFIXES)))
        self.assertGreaterEqual(source, v.encode(v.PUBLISHED[-1]))

    def test_hotfix_releases(self):
        # 0.9.6.1 is the release one number above 0.9.6: larger than it, below 0.9.7, and never a test number.
        self.assertEqual(v.encode('0.9.6.1'), 25808)
        self.assertEqual(v.text(25808), '0.9.6.1')
        self.assertTrue(v.is_release(25808))
        self.assertFalse(v.is_release(25809))
        self.assertEqual(v.next_release('0.9.6.1'), v.encode('0.9.7'))
        with self.assertRaises(ValueError):
            v.check_test('25808')
        self.assertEqual(v.next_test(25807), 25809)
        self.assertEqual(v.first_test_from(25808), 25809)
        v.check_release('0.9.6.1', 25808)
        for value in (25807, 25809):
            with self.assertRaises(ValueError):
                v.check_release('0.9.6.1', value)
        self.assertEqual(v.test_title('0.9.6.1', 1), 25809)
        with self.assertRaisesRegex(ValueError, 'Cut a release'):
            v.test_title('0.9.6.1', 63)   # that is 0.9.7
        for version in ('0.9.6.2', '0.9.6.0', '0.9.6.01', '0.9.5.1'):   # not listed: no release
            with self.assertRaises(ValueError):
                v.encode(version)

    def test_release_and_test_table(self):
        # Every past release, a run of test numbers, this release and the next three: strictly increasing,
        # round-tripping, and "newer" exactly when larger (the updater's rule).
        releases = ['0.9.0', '0.9.1', '0.9.2', '0.9.3', '0.9.4', '0.9.5', '0.9.6', '0.9.7', '0.9.8']
        table = []
        for version in releases:
            table.append((v.encode(version), version))
            room = 15 if version < '0.9.4' else 63
            for n in (1, 2, 18, room) if room == 63 else (1, room):
                if f'{version}.{n}' in v.HOTFIXES:
                    with self.assertRaises(ValueError):
                        v.test_title(version, n)
                    continue
                table.append((v.test_title(version, n), f'{version}.{n}'))
        numbers = [number for number, _ in table]
        self.assertEqual(numbers, sorted(set(numbers)))
        for number, shown in table:
            self.assertEqual(v.text(number), shown)
            major, minor, patch, n = v.decode(number)
            back = v.encode(f'{major}.{minor}.{patch}') + n
            self.assertEqual(back, number)
        # The consoles' test titles when this contract started: black 25697, white 25694..25697.
        self.assertEqual(v.text(25697), '0.9.4.18')
        self.assertLess(25697, v.encode('0.9.5'))
        # The overflow that forced this contract fails loudly with what to do.
        with self.assertRaisesRegex(ValueError, 'Cut a release'):
            v.test_title('0.9.4', 64)
        last = v.encode(v.PUBLISHED[-1])
        after = v.next_release(v.PUBLISHED[-1])
        self.assertEqual(v.next_test(last + 18), last + 19)
        # The counter steps over every release number up to 65422 (owner, 2026-11-20): past 0.9.5.63 it
        # goes on as 0.9.6.2, past the last 0.9 test build into 0.10.0.1.
        self.assertEqual(v.next_test(after - 1), after + 1)
        beyond = v.next_release(v.text(after))
        self.assertEqual(v.next_test(beyond - 1), beyond + 1)
        self.assertEqual(v.text(v.next_test(25806)), '0.9.6.2')   # 25807 and the hotfix 25808 are releases
        self.assertEqual(v.next_test(v.encode('0.10.0') - 1), v.encode('0.10.0') + 1)
        value, seen = last, 0
        while value < v.encode('0.11.0'):   # every step is a test number, never a release number
            value = v.next_test(value)
            self.assertFalse(v.is_release(value))
            seen += 1
        self.assertGreater(seen, 1000)
        self.assertEqual(v.next_test(65421), 65422)   # the real end: 2.15.13.63
        for value in (65423, 65424):
            with self.assertRaises(ValueError):
                v.check_test(str(value))
        with self.assertRaises(ValueError):
            v.next_test(65422)
        # A counter a release left behind, or one sitting on a release number, moves up instead of stranding.
        published = v.PUBLISHED
        try:
            v.PUBLISHED = published + (v.text(after),)              # the next release has shipped
            self.assertEqual(v.first_test_from(after - 1), after + 1)   # its old window is no longer usable
            self.assertEqual(v.first_test_from(after), after + 1)
            self.assertEqual(v.first_test_from(beyond), beyond + 1)
            self.assertEqual(v.first_test_from(after + 5), after + 5)
        finally:
            v.PUBLISHED = published

    def test_test_numbers_never_block_the_next_release(self):
        # A test number is any number above the last published release that is not a release number (owner,
        # 2026-11-20: test consoles count on up to 65422). Derived from the published table, so adding a
        # release after publishing keeps this test valid.
        published = v.PUBLISHED
        tool, header = ROOT / 'tools/build/title-version.py', ROOT / 'apps/breadbox/version.h'
        source = v.header_version(header)
        try:
            for table in (published, published + ((source,) if v.encode(source) > v.encode(published[-1]) else ())):
                v.PUBLISHED = table
                last = v.encode(table[-1])
                after = v.next_release(table[-1])
                beyond = v.next_release(v.text(after))
                for value in (v.next_test(last), after - 1, after + 1, beyond - 1, beyond + 1, v.encode('0.10.0') + 1):
                    with self.subTest(table=table[-1], value=value):
                        self.assertGreaterEqual(v.check_test(str(value))[3], 1)
                for value in (after, beyond, v.encode('0.10.0'), last, last - 1):
                    with self.subTest(table=table[-1], value=value), self.assertRaises(ValueError):
                        v.check_test(str(value))
                v.check_release(source, v.encode(source))   # the tree's own version builds, published or not
        finally:
            v.PUBLISHED = published
        last = v.encode(published[-1])
        after = v.next_release(published[-1])
        run = lambda *a: subprocess.run([sys.executable, str(tool), *a], capture_output=True, text=True).returncode
        self.assertEqual(run('check', str(header), ''), 0)              # a build with no VERSION
        self.assertEqual(run('check', str(header), str(last + 18)), 0)  # a test number
        self.assertNotEqual(run('check', str(header), str(after)), 0)   # the next release's own number
        self.assertEqual(run('check', str(header), str(after + 1)), 0)     # its first test number
        self.assertNotEqual(run('check', str(header), str(v.next_release(v.text(after)))), 0)
        self.assertEqual(run('check', str(header), str(v.next_release(v.text(after)) + 1)), 0)
        self.assertEqual(run('check-release', str(header), str(v.encode(source))), 0)
        for value in (last + 18, after + 1, last - 1):
            self.assertNotEqual(run('check-release', str(header), str(value)), 0)
        releases = ['0.9.0', '0.9.1', '0.9.2', '0.9.3', '0.9.4', '0.9.5', '0.9.6', '0.9.7', '0.9.8']
        # The last representable release has no later release to install over its test builds.
        with self.assertRaisesRegex(ValueError, 'last representable'):
            v.test_title('2.15.14', 1)
        self.assertEqual(v.next_release('0.9.18'), v.encode('0.10.0'))
        # Release numbers are never test numbers and the other way round.
        for version in releases:
            with self.assertRaises(ValueError):
                v.check_test(str(v.encode(version)))
        for n in (16790, 25614, 65535):
            with self.assertRaises(ValueError):
                v.check_test(str(n))

    def test_no_alias_or_field_carry(self):
        for version in ['0.16.0', '3.0.0', '2.16.0', '0.0.64', '1.0.64', '0.9.19', '0.10.16', '2.15.15',
                        '0.05.0', '-1.0.0', '0.5.0-rc4', '0.5']:
            with self.subTest(version=version), self.assertRaises(ValueError):
                v.encode(version)
        # Every permitted release and test number is unique and increasing, and decodes back.
        last = -1
        seen = 0
        for major in range(3):
            for minor in range(16):
                for patch in range(64):
                    if (major, minor) < (0, 9):
                        continue   # below the first public release: never decoded
                    try:
                        release = v.encode(f'{major}.{minor}.{patch}')
                    except ValueError:
                        continue
                    self.assertGreater(release, last)
                    room = 15 if (major, minor) == (0, 9) and patch < 4 else 63
                    for n in range(room + 1):
                        self.assertEqual(v.decode(release + n), (major, minor, patch, n))
                    last = release + room
                    seen += 1
        # 0.9: 0.9.0..0.9.18 (19); 0.10..0.15: 6*16; 1.x: 16*16; 2.0..2.14: 15*16; 2.15: 0..14.
        self.assertEqual(seen, 19 + 6 * 16 + 16 * 16 + 15 * 16 + 15)
        # Development-only counters and the Old's pre-0.9.0 test series are never releases or test numbers.
        for value in list(range(16000, 17000)) + [25614]:
            self.assertIsNone(v.decode(value))

    def test_only_make_release_packages_the_release_number(self):
        """Every CIA route except make release takes a test number or stops; no variable, goal or environment
        brings the release number anywhere else (reviews of 6efe76a2 finding 3 and of 22a96d34)."""
        repo = Path(__file__).resolve().parents[2]
        release = str(v.encode(v.header_version(repo / "apps/breadbox/version.h")))
        test_number = str(v.next_test(v.encode(v.PUBLISHED[-1]) + 18))
        after = str(v.next_release(v.PUBLISHED[-1]))   # the next release's own number: never a test number
        def make(*args, env=None):
            # -o app: the dry run never builds the executable; MAKE carries it into cia-development's sub-make.
            return subprocess.run(['make', '-s', '-n', '-o', 'app', '-C', str(repo), 'MAKE=make -o app', *args],
                                  capture_output=True, text=True, env={**os.environ, **(env or {})})
        refusals = (
            (('cia',), {}, 'needs VERSION=N'), (('cia-development',), {}, 'needs VERSION=N'),   # explicit development target
            (('cxi',), {}, 'needs VERSION=N'), (('breadbox',), {}, 'needs VERSION=N'),
            (('cia', 'VERSION=' + release), {}, 'is not a test number'),
            (('cia-development', 'VERSION=' + after), {}, 'is not a test number'),
            (('cia',), {'VERSION': release}, 'is not a test number'),
            (('cia', 'TITLE_VERSION=' + after), {}, 'TITLE_VERSION is derived'),
            (('cia', 'VERSION=' + test_number, 'TITLE_VERSION=' + test_number), {}, 'TITLE_VERSION is derived'),
            (('cia',), {'TITLE_VERSION': release}, 'TITLE_VERSION is derived'),
            (('cia-development',), {'BB_RELEASE_PACKAGE': '1'}, 'needs VERSION=N'),
            (('release', 'VERSION=' + test_number), {}, 'takes no VERSION'),
            (('release',), {'VERSION': test_number}, 'takes no VERSION'),
            (('release', 'cia'), {}, 'runs alone'), (('release', 'cia-development'), {}, 'runs alone'))
        for args, env, words in refusals:
            result = make(*args, env=env)
            self.assertNotEqual(result.returncode, 0, (args, env))
            self.assertIn(words, result.stderr, (args, env))
            self.assertNotIn('-ver ' + release, result.stdout, (args, env))
        # The test routes package exactly the test number; only the release recipe computes the release number.
        for goal in ('cia', 'cxi', 'cia-development', 'breadbox'):
            for env in ({}, {'BB_RELEASE_PACKAGE': '1'}):
                out = make(goal, 'VERSION=' + test_number, env=env)
                self.assertEqual(out.returncode, 0, (goal, out.stderr))
                self.assertEqual(set(re.findall(r'-ver (\S+)', out.stdout)), {test_number}, goal)
        out = make('release')
        self.assertEqual(out.returncode, 0, out.stderr)
        self.assertEqual(set(re.findall(r'-ver (\S+)', out.stdout)), {'$(python3'}, out.stdout[-400:])
        self.assertIn('title-version.py encode', out.stdout)
        # The recipe that packages checks its own number, so goals and variables a caller sets cannot skip it
        # MAKECMDGOALS=app can hide the packaging goal at parse time. Run for real with tools
        # that would fail loudly if reached; the check stops it first.
        for args in (('cia', 'MAKECMDGOALS=app', 'VERSION=' + release), ('cxi', 'MAKECMDGOALS=app', 'VERSION=' + after),
                     ('cia', 'MAKECMDGOALS=app', 'VERSION=' + test_number, 'package_cia=', 'package_cxi=')):
            result = subprocess.run(['make', '-o', 'app', '-C', str(repo), 'MAKEROM=false', 'BANNERTOOL=false', *args],
                                    capture_output=True, text=True)
            self.assertNotEqual(result.returncode, 0, args)
            if 'package_cia=' not in args:
                self.assertIn('is not a test-build number', result.stdout + result.stderr, args)
            self.assertNotIn('makerom', (result.stdout + result.stderr).lower(), args)
        # `make -i` ignores failed recipe lines: the checks and makerom are one shell command, so a failed check
        # still keeps makerom from running, including with `make -i cia MAKECMDGOALS=app VERSION=25807`.
        # The release ELF check runs in that chain too, before packaging. A header
        # naming the next release cannot package an ELF that shows another version.
        with tempfile.TemporaryDirectory() as td:
            td = Path(td)
            ran = td / 'makerom-ran'
            fake = td / 'makerom'
            fake.write_text(f'#!/bin/sh\necho "$@" >> {ran}\n')
            fake.chmod(0o755)
            header = td / 'version.h'
            header.write_text(f'#define BB_VERSION "{v.text(v.next_release(v.text(int(release))))}"\n')   # 0.9.6
            (td / 'out.elf').write_bytes(b'\0BreadBox/' + v.text(int(release)).encode() + b'\0')
            output = os.path.relpath(td / 'out', repo / 'build/3ds')
            for args in (('cia', 'MAKECMDGOALS=app', 'VERSION=' + after), ('cxi', 'MAKECMDGOALS=app', 'VERSION=' + after),
                         ('release', 'APP_VERSION_HEADER=' + str(header), 'APP_OUTPUT=' + output)):
                result = subprocess.run(['make', '-i', '-o', 'app', '-C', str(repo), 'MAKEROM=' + str(fake),
                                         'BANNERTOOL=true', *args], capture_output=True, text=True)
                self.assertFalse(ran.exists(), (args, ran.read_text() if ran.exists() else ''))
            self.assertIn('the ELF says ' + v.text(int(release)), result.stdout + result.stderr)
        # The release recipe computes its number; an override is ignored.
        out = make('release', 'RELEASE_NUMBER=' + test_number, 'package_cia=', 'package_cxi=')
        self.assertEqual(set(re.findall(r'-ver (\S+)', out.stdout)), {'$(python3'}, out.stdout[-300:])
        self.assertIn('check-release', out.stdout)
        self.assertEqual(subprocess.run(['make', '-s', '-C', str(repo), 'print-title-version', 'VERSION=' + test_number],
                                        capture_output=True, text=True).stdout.strip(), test_number)

    def test_published_release_still_builds(self):
        """Right after the tree's version ships (PUBLISHED gains it) the tree still says it and must build; test
        numbers then sit above it. Derived from the header and the table, so it holds for
        0.9.6 and later too."""
        last = v.PUBLISHED[-1]
        v.check_release(last, v.encode(last))
        with self.assertRaises(ValueError):
            v.check_release(v.PUBLISHED[-2], v.encode(v.PUBLISHED[-2]))
        source = v.header_version(ROOT / 'apps/breadbox/version.h')
        published = v.PUBLISHED
        try:
            if source not in published:
                v.PUBLISHED = published + (source,)
            v.check_release(source, v.encode(source))
            v.check_test(v.next_test(v.encode(source)))
            with self.assertRaises(ValueError):
                v.check_test(v.encode(source) - 1)   # below the release just published
        finally:
            v.PUBLISHED = published

    def test_private_counters(self):
        for n in [0, 5136, 5147, 65535]:
            self.assertEqual(v.counter(str(n)), n)
        for n in ['-1', '65536', '5.0', '', '05136']:
            with self.subTest(n=n), self.assertRaises(ValueError):
                v.counter(n)

    def test_portable_contract(self):
        subprocess.run([sys.executable, str(ROOT / 'tools/build/title-version.py'), 'header', '--check'], check=True)
        with tempfile.TemporaryDirectory() as tmp:
            binary = Path(tmp) / 'portable'
            subprocess.run([os.environ.get('CC', 'cc'), '-std=c99', '-Wall', '-Wextra', '-Werror',
                            str(ROOT / 'tests/title_version/portable.c'), '-o', str(binary)], check=True)
            pairs = []
            for value in list(range(25600, 26700)) + [16790, 32783, 32846, 65423, 65486, 65487, 65535]:
                pairs += [str(value), v.text(value)]
            subprocess.run([str(binary), *pairs], check=True)
        for value in range(65536):
            result = v.decode(value)
            if result is not None:
                major, minor, patch, n = result
                self.assertEqual(v.encode(f'{major}.{minor}.{patch}') + n, value)
            else:
                self.assertTrue(value < 25615 or value > 65423 + 63, value)
        for value in (16641, 25600, 25614):
            self.assertIsNone(v.decode(value))

    def test_real_tmd_offsets(self):
        # Nonaligned section sizes, all supported RSA/ECDSA signature layouts.
        # 5136 is the first current private counter corrupted by stock makerom.
        for signature, size in [(0x10000, 0x240), (0x10001, 0x140), (0x10002, 0x80),
                                (0x10003, 0x240), (0x10004, 0x140), (0x10005, 0x80)]:
            align = lambda n: (n + 63) & ~63
            tmd_at = align(0x2020) + align(23) + align(81)
            data = bytearray(tmd_at + size + 0x9e)
            struct.pack_into('<IHHIII', data, 0, 0x2020, 0, 0, 23, 81, size + 0x9e)
            struct.pack_into('>I', data, tmd_at, signature)
            struct.pack_into('>H', data, tmd_at + size + 0x9c, 5136)
            with tempfile.TemporaryDirectory() as tmp:
                cia = Path(tmp) / 'test.cia'
                cia.write_bytes(data)
                self.assertEqual(v.cia_version(cia), 5136)
                for title in [0x000400000B0B0B00, 0x000400000C3D3D00]:
                    struct.pack_into('>Q', data, tmd_at + size + 0x4c, title)
                    cia.write_bytes(data)
                    self.assertEqual(v.cia_version(cia, title), 5136)
                    with self.assertRaises(ValueError):
                        v.cia_version(cia, title ^ 0x100)

                # Truncation and invalid signature cannot silently pass validation.
                cia.write_bytes(data[:-1])
                with self.assertRaises(ValueError):
                    v.cia_version(cia)
                struct.pack_into('>I', data, tmd_at, 0xffffffff)
                cia.write_bytes(data)
                with self.assertRaises(ValueError):
                    v.cia_version(cia)


if __name__ == '__main__':
    unittest.main()
