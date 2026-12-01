#!/usr/bin/env python3
"""check-gb-layer3d.py ELF: the default executable carries Game Boy and Game Boy Color with their layered 3D (the right
eye, systems/gb/gb_stereo_*, and the runner's stereo path); a build made with BB_GB_LAYER3D=0 carries none of it, so no
stereo render target can be made for a Game Boy game."""
import os, subprocess, sys
NM = '/opt/devkitpro/devkitARM/bin/arm-none-eabi-nm'
elf = sys.argv[1]
# Defined symbols only: the Game Boy glue keeps weak references to the right eye's hooks (systems/gb/gb_retro.c).
names = {line.split()[-1] for line in subprocess.check_output([NM, '--defined-only', elf], text=True).splitlines() if line.strip()}
if 'bb_system_gb' not in names:
    sys.exit(f'check-gb-layer3d: {elf} has no Game Boy system (bb_system_gb): the default build must carry it')
stereo = sorted(n for n in names if n.startswith(('bb_gb_stereo', 'bb_retro_ctr_stereo', 'bb_retro_ctr_frame_skipped')))
gpu = sorted(n for n in names if n.startswith(('bb_gb_stereo_gpu_', 'gb_stereo_gpu_shbin')))
if gpu:
    sys.exit('check-gb-layer3d: the experimental PICA compositor is linked: ' + ', '.join(gpu))
if os.environ.get('BB_GB_LAYER3D', '1') != '0':
    required = {'bb_gb_stereo_cpu_init', 'bb_gb_stereo_cpu_draw', 'bb_gb_stereo_cpu_release', 'bb_retro_ctr_stereo'}
    missing = sorted(required - names)
    if missing:
        sys.exit('check-gb-layer3d: required CPU compositor or runner symbols missing: ' + ', '.join(missing))
    print(f'check-gb-layer3d: Game Boy CPU layered 3D present ({len(stereo)} symbols)')
elif stereo:
    sys.exit('check-gb-layer3d: Game Boy layered 3D code is in a BB_GB_LAYER3D=0 build: ' + ', '.join(stereo))
else:
    print('check-gb-layer3d: BB_GB_LAYER3D=0 build, layered 3D for Game Boy not built')
