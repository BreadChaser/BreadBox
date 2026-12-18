#!/usr/bin/env python3
"""Run two isolated libretro cores and compare raw pictures, audio, and batteries."""
import argparse
import array
import cmath
import csv
import hashlib
import json
import math
from pathlib import Path
import shutil
import subprocess
import sys


def sha(path):
    with open(path, 'rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def picture(a, b):
    a, b = a.read_bytes().split(b'\n', 3)[3], b.read_bytes().split(b'\n', 3)[3]
    if len(a) != 240*160*3 or len(b) != len(a):
        raise ValueError('Expected 240x160 RGB pictures')
    diff = [abs(x-y) for x, y in zip(a, b)]
    return {'pixels': sum(any(diff[i:i+3]) for i in range(0, len(diff), 3)),
            'max_channel': max(diff), 'mean_channel': sum(diff)/len(diff)}


def spectrum(values):
    """Hann-windowed 1024 point FFT, summed into eight octave-like bands."""
    n = 1024
    data = [complex(values[i] * (0.5-0.5*math.cos(2*math.pi*i/(n-1)))) for i in range(n)]
    j = 0
    for i in range(1, n):
        bit = n >> 1
        while j & bit:
            j ^= bit
            bit >>= 1
        j ^= bit
        if i < j:
            data[i], data[j] = data[j], data[i]
    width = 2
    while width <= n:
        step = cmath.exp(-2j*math.pi/width)
        for start in range(0, n, width):
            w = 1
            for i in range(width//2):
                u, v = data[start+i], w*data[start+i+width//2]
                data[start+i], data[start+i+width//2] = u+v, u-v
                w *= step
        width *= 2
    edges = [1, 2, 4, 8, 16, 32, 64, 128, 513]
    power = [sum(abs(x)**2 for x in data[a:b]) for a, b in zip(edges, edges[1:])]
    total = sum(power)
    return [p/total if total else 0 for p in power]


def pcm(path, rate):
    raw = array.array('h', path.read_bytes())
    if sys.byteorder != 'little':
        raw.byteswap()
    # Compare at 8192 Hz without depending on the cores' sample rates/batch sizes.
    mono = [(raw[i]+raw[i+1])/65536 for i in range(0, len(raw), 2)]
    n = int(len(mono)*8192/rate)
    return [mono[min(int(i*rate/8192), len(mono)-1)] for i in range(n)]


def stereo_levels(path):
    raw = array.array('h', path.read_bytes())
    if sys.byteorder != 'little':
        raw.byteswap()
    return [math.sqrt(sum((v/32768)**2 for v in raw[channel::2]) /
                      max(1, len(raw)//2)) for channel in (0, 1)]


def audio(a, b, rates):
    stereo = [stereo_levels(a), stereo_levels(b)]
    a, b = pcm(a, rates[0]), pcm(b, rates[1])
    n = min(len(a), len(b), 4096)
    if n < 1536:
        return {'status': 'insufficient audio'}
    a, b = a[-n:], b[-n:]
    # Fixed overlap and +/-20 ms search. A positive shift advances reference audio.
    def error(shift):
        return sum((a[i]-b[i+shift])**2 for i in range(164, n-164, 4))
    shift = min(range(-164, 165, 4), key=lambda offset: (error(offset), abs(offset)))
    shift = min(range(max(-164, shift-3), min(164, shift+3)+1), key=lambda offset: (error(offset), abs(offset)))
    x, y = a[164:n-164], b[164+shift:n-164+shift]
    rms = lambda v: math.sqrt(sum(z*z for z in v)/len(v))
    levels = [rms(x), rms(y)]
    bands = [spectrum(x[-1024:]), spectrum(y[-1024:])]
    return {'shift_ms': shift*1000/8192, 'alignment_at_limit': abs(shift)==164, 'rms': levels,
            'level_db': 20*math.log10(max(levels[0], 1e-12)/max(levels[1], 1e-12)),
            'aligned_rms_error': rms([u-v for u, v in zip(x, y)]),
            'spectrum_l1': sum(abs(u-v) for u, v in zip(*bands)),
            'band_power': bands, 'stereo_rms': stereo, 'analysis_rate': 8192}


def freezes(path, threshold=120):
    with path.open() as stream:
        rows = list(csv.DictReader(stream))
    suspects, start = [], 0
    for i in range(1, len(rows)+1):
        if i < len(rows) and rows[i]['picture_hash'] == rows[start]['picture_hash']:
            continue
        if i-start >= threshold and any(int(r['input']) for r in rows[start:i]):
            suspects.append({'first': start, 'last': i-1, 'frames': i-start})
        start = i
    return suspects


def run(args):
    output = Path(args.output).resolve()
    output.mkdir(parents=True, exist_ok=False)
    rom, script = Path(args.rom).resolve(), Path(args.script).resolve()
    result = {'rom_sha256': sha(rom), 'script_sha256': sha(script),
              'frames': args.frames, 'captures': args.captures, 'cores': {}, 'pictures': {}, 'audio': {}}
    rates = []
    for name, core in [('gpsp', args.gpsp), ('mgba', args.mgba)]:
        if shutil.disk_usage(output).free < 5*1024**3:
            raise RuntimeError('Home disk has less than 5 GiB free; stopping')
        dest = output/name
        dest.mkdir()
        command = [str(Path(args.runner).resolve()), str(Path(core).resolve()), str(rom), str(script),
                   str(args.frames), args.captures, str(dest), str(Path(args.system_dir).resolve())]
        with (dest/'stdout.txt').open('w') as stdout, (dest/'stderr.txt').open('w') as stderr:
            try:
                proc = subprocess.run(command, stdout=stdout, stderr=stderr, timeout=args.timeout)
                status = proc.returncode
            except subprocess.TimeoutExpired:
                status = 'timeout'
        result['cores'][name] = {'sha256': sha(core), 'status': status,
                                 'version': (dest/'stdout.txt').read_text().splitlines()[0]
                                 if (dest/'stdout.txt').stat().st_size else ''}
        if status == 0:
            result['cores'][name]['frozen_picture_suspects'] = freezes(dest/'trace.csv')
            rates.append(float((dest/'av.txt').read_text().split()[1]))
    if all(c['status'] == 0 for c in result['cores'].values()):
        for frame in map(int, args.captures.split(',')):
            stem = f'{frame:06}'
            result['pictures'][stem] = picture(output/'gpsp'/f'{stem}.ppm', output/'mgba'/f'{stem}.ppm')
            result['audio'][stem] = audio(output/'gpsp'/f'{stem}.pcm', output/'mgba'/f'{stem}.pcm', rates)
        batteries = [(output/n/'battery.sav').read_bytes() for n in ('gpsp', 'mgba')]
        size = min(map(len, batteries))
        result['save'] = {'sizes': list(map(len, batteries)), 'equal': batteries[0] == batteries[1],
                          'common_prefix_equal': batteries[0][:size] == batteries[1][:size],
                          'note': 'Byte equality only; padded chip views and RTC metadata can differ.'}
    (output/'result.json').write_text(json.dumps(result, indent=2)+'\n')
    print(json.dumps(result, indent=2))


def main():
    p = argparse.ArgumentParser(description=__doc__)
    for key in ('runner', 'gpsp', 'mgba', 'rom', 'script', 'output'):
        p.add_argument('--'+key, required=True)
    p.add_argument('--system-dir', default='/nonexistent')
    p.add_argument('--frames', type=int, default=1200)
    p.add_argument('--captures', default='299,599,1199')
    p.add_argument('--timeout', type=int, default=180)
    run(p.parse_args())


if __name__ == '__main__':
    main()
