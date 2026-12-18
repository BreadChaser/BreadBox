#!/usr/bin/env python3
"""Make a link-only copy of libctru with the forwarder-only calls in the menu gaps."""
import pathlib
import re
import subprocess
import sys

CALLS = frozenset((
    'AM_GetNumExistingContentInfos',
    'AM_GetTitleCount',
    'AM_GetTitleList',
    'AM_GetTitleProductCode',
    'AM_ListExistingContentInfos',
    'APT_ReceiveDeliverArg',
    'camInit',
    'camExit',
    'CAMU_SetSize',
    'CAMU_SetOutputFormat',
    'CAMU_SetFrameRate',
    'CAMU_SetNoiseFilter',
    'CAMU_SetAutoExposure',
    'CAMU_SetAutoWhiteBalance',
    'CAMU_SetTrimming',
    'CAMU_Activate',
    'CAMU_GetMaxBytes',
    'CAMU_SetTransferBytes',
    'CAMU_ClearBuffer',
    'CAMU_StartCapture',
    'CAMU_SetReceiving',
    'CAMU_StopCapture',
))

EXTRA_RENAMES = (
    ('.rodata.camInit.str1.4', '.bb_menu.text.camInit_str'),
    ('.bss.camRefCount', '.bb_late.bss'),
    ('.bss.camHandle', '.bb_late.bss'),
)

objdump, objcopy, lib, output = sys.argv[1:]
names = subprocess.check_output([objdump, '-h', lib], text=True)
sections = re.findall(r'^\s+\d+\s+(\.(?:text|rodata|bss)\.[A-Za-z0-9_.-]+)\s+', names, re.M)
for call in sorted(CALLS):
    if sections.count('.text.' + call) != 1:
        raise SystemExit(f'forwarder-libctru: expected one SDK section for {call}')
for src, _ in EXTRA_RENAMES:
    if sections.count(src) != 1:
        raise SystemExit(f'forwarder-libctru: expected one SDK section for {src}')

out = pathlib.Path(output)
tmp = out.with_suffix('.tmp')
renames = [f'--rename-section=.text.{call}=.bb_menu.text.{call}' for call in sorted(CALLS)]
renames += [f'--rename-section={src}={dst}' for src, dst in EXTRA_RENAMES]
subprocess.run([objcopy, *renames, lib, str(tmp)], check=True)
tmp.replace(out)
