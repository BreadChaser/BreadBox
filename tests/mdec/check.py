#!/usr/bin/env python3
"""Compare the production RGB24 kernel with the former decoder arithmetic."""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('target', choices=('host', 'arm'))
target = parser.parse_args().target
flags = ['-O2', '-fwrapv']
launcher = []
if target == 'arm':
    compiler = shutil.which(os.environ.get('ARM_TEST_CC') or 'arm-linux-gnueabihf-gcc')
    qemu_name = os.environ.get('ARM_TEST_QEMU')
    qemu = shutil.which(qemu_name) if qemu_name else (
        shutil.which('qemu-arm') or shutil.which('qemu-arm-static'))
    if not compiler or not qemu:
        parser.exit(1, 'MDEC ARM requires ARM Linux GCC and QEMU. Set ARM_TEST_CC and ARM_TEST_QEMU.\n')
    flags += ['-marm', '-march=armv6k', '-mtune=mpcore', '-mfpu=vfp', '-mfloat-abi=hard', '-static']
    launcher = [qemu]
else:
    compiler = os.environ.get('CC') or 'cc'


root = Path(__file__).resolve().parents[2]
source_text = (root / 'core/libpcsxcore/mdec.c').read_text()
production = ''.join(source_text[source_text.index(start):source_text.index(end)]
                     for start, end in (
                         ('#define\tMULR', '#define\tMAKERGB15'),
                         ('static inline int clamp8', '#define CLAMP_SCALE8'),
                         ('static inline unsigned char mdec_sample8', 'static void yuv2rgb24'),
                     ))
code = r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
typedef uint8_t u8;
''' + production + r'''

static uint8_t old_channel(uint32_t y, uint32_t chroma)
{
    uint32_t rounded = (y << 10) + chroma + (1u << 19);
    int level = (int)(rounded >> 20);
    if (level >= 2048)
        level -= 4096;
    level += 128;
    return level < 0 ? 0 : level > 255 ? 255 : level;
}

static void check_quad(int y[10], int cr, int cb)
{
    const int indices[] = {0, 1, 8, 9};
    const int targets[] = {0, 3, 48, 51};
    const uint32_t chroma[] = {1434u * cr, -351u * cb - 728u * cr, 1807u * cb};
    uint8_t actual[54], expected[54];
    memset(actual, 0xa5, sizeof(actual));
    memset(expected, 0xa5, sizeof(expected));
    for (int i = 0; i < 4; i++)
        for (int c = 0; c < 3; c++)
            expected[targets[i] + c] = old_channel(y[indices[i]], chroma[c]);

    putquadrgb24(actual, y, cr, cb);
    assert(!memcmp(actual, expected, sizeof(actual)));
}

static uint32_t random32(void)
{
    static uint32_t seed = 1;
    seed = 1664525 * seed + 1013904223;
    return seed;
}

int main(void)
{
    int y[10] = {0};
    // Y is shifted left by 10. For any fixed chroma, sweeping the 22
    // surviving Y bits enumerates every upper-22-bit rounded sum in
    // each channel. The ten other bits never affect the output shift.
    for (int i = 0; i < (1 << 22); i += 4) {
        y[0] = i;
        y[1] = i + 1;
        y[8] = i + 2;
        y[9] = i + 3;
        check_quad(y, -671, 339);
    }
    for (int i = 0; i < 100000; i++) {
        int cr = (int32_t)random32();
        int cb = (int32_t)random32();
        for (int j = 0; j < 10; j++)
            y[j] = (int32_t)random32();
        check_quad(y, cr, cb);
    }
    puts("MDEC RGB24: all 4194304 rounded sum classes per channel and 100000 mixed quads match");
}
'''

with tempfile.TemporaryDirectory(prefix='mdec-check-') as directory:
    work = Path(directory)
    source, executable = work / 'check.c', work / 'check'
    source.write_text(code)
    if target == 'arm':
        assembly = work / 'check.s'
        subprocess.run([compiler, *flags, '-D_3DS', '-S', source, '-o', assembly], check=True)
        if not re.search(r'^[ \t]*ssat[ \t]+.*asr #20', assembly.read_text(), re.M):
            parser.exit(1, 'MDEC ARM build is missing the decoder saturation instruction.\n')
        source = assembly
    subprocess.run([compiler, *flags, source, '-o', executable], check=True)
    subprocess.run([*launcher, executable], check=True)
