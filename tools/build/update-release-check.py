#!/usr/bin/env python3
"""Fail closed before packaging updater builds for publication."""
from pathlib import Path
import argparse,sys
p=argparse.ArgumentParser(description=__doc__)
p.add_argument('elf',type=Path)
p.add_argument('--private',action='store_true')
p.add_argument('--development-package',action='store_true')
p.add_argument('--title-version',help='the CIA title number: must be this source\'s release number')
a=p.parse_args()
image=a.elf.read_bytes()
if a.title_version is not None:
 import importlib.util,re
 spec=importlib.util.spec_from_file_location('title_version',Path(__file__).with_name('title-version.py'))
 tv=importlib.util.module_from_spec(spec);spec.loader.exec_module(tv)
 shown=re.findall(rb'BreadBox/([0-9]+\.[0-9]+\.[0-9]+(?:\.[0-9]+)?)\x00',image)
 if len(set(shown))!=1:sys.exit('Cannot find the one BB_VERSION in the ELF')
 if not tv.is_release(a.title_version):sys.exit(f'Title {a.title_version} ({tv.text(a.title_version)}) is a test number: releases use release numbers only')
 if tv.encode(shown[0].decode())!=int(a.title_version):sys.exit(f'Title {a.title_version} is {tv.text(a.title_version)}, the ELF says {shown[0].decode()}')
if a.title_version is not None and b'romfs:/cores/gb.bin' not in image:
 sys.exit('Releases carry Game Boy and Game Boy Color: this ELF was built with BB_EXPERIMENTAL_GB=0')
if a.title_version is not None and b'romfs:/cores/nes.bin' not in image:
 sys.exit('Releases carry NES: this ELF was built with BB_EXPERIMENTAL_NES=0')
if b'BB_OLDMODE=1:' in image and not a.development_package:
 sys.exit('Old-mode instrumentation requires cia-development')
if b'autosavetest=' in image and not a.development_package:
 sys.exit('The auto-save test switch writes saves: it needs a development build (BB_AUTOSAVE_TEST), never a release')
# The parser's own words, end byte included: a recorded clip's information has a line `gldbg=%d` in every build.
if a.title_version is not None and any(word in image for word in (b'gldbg=\0', b'rttcache=old\0', b'texmemo=old\0')):
 sys.exit('A release must not obey the test switches: this ELF was built with BB_DEV_REMOTE=1')
if any(marker in image for marker in (b'BB_UPDATE_DEV_URL=', b'BB_UI_FIXTURES=1')) and not a.development_package:
 sys.exit('Refusing update development URL in CIA/release packaging; emulator fixtures require cia-development')
print('Release updater URL checks passed')
