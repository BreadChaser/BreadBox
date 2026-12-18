#!/usr/bin/env python3
"""Behavioral checks for the differential metrics, independent of ROMs and cores."""
import array
import importlib.util
import math
import argparse
import subprocess
import contextlib
import io
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

spec = importlib.util.spec_from_file_location('compare', Path(__file__).with_name('compare.py'))
compare = importlib.util.module_from_spec(spec)
spec.loader.exec_module(compare)
spec_timeline = importlib.util.spec_from_file_location('timeline', Path(__file__).with_name('timeline.py'))
timeline = importlib.util.module_from_spec(spec_timeline)
spec_timeline.loader.exec_module(timeline)


class Metrics(unittest.TestCase):
    def test_recorder_protocol(self):
        root = Path(__file__).resolve().parents[2]
        here = Path(__file__).resolve().parent
        with tempfile.TemporaryDirectory() as directory:
            directory = Path(directory)
            include = '-I'+str(root/'gba-core/libretro/libretro-common/include')
            runner, core = directory/'runner', directory/'fixture.so'
            subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror',
                            '-Wno-misleading-indentation', include, str(here/'runner.c'),
                            '-ldl', '-o', str(runner)], check=True)
            subprocess.run(['cc', '-shared', '-fPIC', include, str(here/'fixture.c'),
                            '-o', str(core)], check=True)
            rom, script = directory/'fixture.gba', directory/'input'
            rom.write_bytes(bytes(192))
            script.write_text('2 4 8\n')
            args = argparse.Namespace(output=str(directory/'result'), rom=str(rom),
                                      script=str(script), frames=16, captures='3,15',
                                      runner=str(runner), gpsp=str(core), mgba=str(core),
                                      system_dir=str(directory), timeout=10)
            with contextlib.redirect_stdout(io.StringIO()), patch.object(
                    compare.shutil, 'disk_usage', return_value=argparse.Namespace(free=6*1024**3)):
                compare.run(args)
            result = json.loads((directory/'result/result.json').read_text())
            self.assertTrue(result['save']['equal'])
            self.assertEqual(result['pictures']['000003']['pixels'], 0)
            battery = (directory/'result/gpsp/battery.sav').read_bytes()
            self.assertEqual(battery[2:4], b'\x08\x08')
            self.assertEqual(battery[4], 0)
            events = (directory/'result/gpsp/io.csv').read_text().splitlines()
            self.assertEqual(events[1], '0,0,0128,2000,08000100,12,160')
            self.assertEqual(events[-1], '# events=16 limit=250000')
            stats = json.loads((directory/'result/gpsp/audio-stats.json').read_text())
            self.assertEqual(stats, {'sample_pairs':8192,'rail_samples':[16,16],'peak':32768})
            clips = json.loads((directory/'result/gpsp/mixer-clips.json').read_text())
            self.assertEqual(clips, {'positive':16,'negative':0,'samples':16384})
            self.assertEqual((directory/'result/gpsp/clipping.csv').read_text().splitlines()[1],
                             '0,1,0,1024')
            self.assertEqual(result['audio']['000015']['level_db'], 0)
            script.write_text('')
            seeded = directory/'seeded'
            seeded.mkdir()
            import os
            environment = dict(os.environ, GBA_MATCH_BATTERY=str(
                directory/'result/gpsp/battery.sav'))
            subprocess.run([str(runner),str(core),str(rom),str(script),'1','0',
                            str(seeded),str(directory)],env=environment,check=True)
            self.assertEqual((seeded/'battery.sav').read_bytes()[1:],battery[1:])
            bad = directory/'bad.sav'
            bad.write_bytes(b'bad')
            environment['GBA_MATCH_BATTERY']=str(bad)
            self.assertEqual(subprocess.run([str(runner),str(core),str(rom),
                str(script),'1','0',str(seeded),str(directory)],
                env=environment,stderr=subprocess.DEVNULL).returncode,2)


    def test_save_bus(self):
        root = Path(__file__).resolve().parents[2]
        with tempfile.TemporaryDirectory() as directory:
            binary = Path(directory)/'save-bus'
            subprocess.run(['cc', '-std=c11', '-Wall', '-Wextra', '-Werror',
                            '-fsanitize=address,undefined', '-I'+str(root/'gba-core'),
                            str(root/'tests/gba_match/save_bus.c'), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_disconnected_serial_probe(self):
        root = Path(__file__).resolve().parents[2]
        with tempfile.TemporaryDirectory() as directory:
            binary = Path(directory)/'serial-probe'
            subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror',
                            '-Wno-old-style-declaration', '-DINLINE=inline',
                            '-fsanitize=address,undefined', '-I'+str(root/'gba-core'),
                            '-I'+str(root/'gba-core/libretro/libretro-common/include'),
                            str(root/'tests/gba_match/serial_probe.c'),
                            str(root/'gba-core/serial.c'), '-o', str(binary)], check=True)
            subprocess.run([str(binary)], check=True)

    def test_startup_picture_quantization(self):
        with tempfile.TemporaryDirectory() as directory:
            a, b = Path(directory)/'a', Path(directory)/'b'
            a.write_bytes(b'P6\n240 160\n255\n'+bytes([255,255,255])*38400)
            b.write_bytes(b'P6\n240 160\n255\n'+bytes([255,251,255])*38400)
            self.assertEqual(timeline.image5(a), timeline.image5(b))
            b.write_bytes(b'P6\n240 160\n255\n'+bytes([255,239,255])*38400)
            self.assertNotEqual(timeline.image5(a), timeline.image5(b))

    def test_picture(self):
        with tempfile.TemporaryDirectory() as directory:
            a, b = Path(directory)/'a', Path(directory)/'b'
            image = bytearray(240*160*3)
            a.write_bytes(b'P6\n240 160\n255\n'+image)
            image[7] = 12
            b.write_bytes(b'P6\n240 160\n255\n'+image)
            diff = compare.picture(a, b)
            self.assertEqual(diff['pixels'], 1)
            self.assertEqual(diff['max_channel'], 12)

    def test_shift_and_level(self):
        with tempfile.TemporaryDirectory() as directory:
            files = [Path(directory)/x for x in ('a', 'b')]
            for path, shift, gain in zip(files, (0, 32), (1, .5)):
                samples = array.array('h')
                for i in range(8192):
                    value = int(gain*12000*(math.sin((i-shift)*.17)+.3*math.sin((i-shift)*.041)))
                    samples.extend((value, value))
                if __import__('sys').byteorder != 'little':
                    samples.byteswap()
                path.write_bytes(samples.tobytes())
            result = compare.audio(*files, (8192, 8192))
            self.assertAlmostEqual(result['shift_ms'], 32*1000/8192, places=3)
            self.assertAlmostEqual(result['level_db'], 6.02, delta=.05)
            self.assertLess(result['spectrum_l1'], .001)

    def test_freeze_is_only_a_suspect(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory)/'trace.csv'
            path.write_text('frame,input,picture_hash\n'+''.join(f'{i},{int(i>10)},abc\n' for i in range(150)))
            self.assertEqual(compare.freezes(path)[0]['frames'], 150)
            self.assertEqual(compare.freezes(path, 151), [])

    def test_silence(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory)/'silence'
            path.write_bytes(bytes(8192*4))
            result = compare.audio(path, path, (8192, 8192))
            self.assertEqual(result['rms'], [0, 0])
            self.assertEqual(result['shift_ms'], 0)
            self.assertEqual(result['level_db'], 0)
            self.assertEqual(result['spectrum_l1'], 0)


if __name__ == '__main__':
    unittest.main()
