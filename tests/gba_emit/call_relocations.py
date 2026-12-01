#!/usr/bin/env python3
"""Exercise the ARM call relocation hook on a real assembled object."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / 'tools/build'))
from core_calls import retarget

prefix = Path(os.environ.get('DEVKITARM', '/opt/devkitpro/devkitARM')) / 'bin/arm-none-eabi-'
with tempfile.TemporaryDirectory() as directory:
    tmp = Path(directory)
    incoming = tmp / 'input.o'
    caller = tmp / 'caller.bin'
    asm = '''
.syntax unified
.arm
.section .text.emit,"ax",%progbits
bl old
bl old
b old
.section .text.other,"ax",%progbits
bl old
.section .text.old,"ax",%progbits
.type old,%function
old: bx lr
.size old, .-old
.section .text.fast,"ax",%progbits
.type fast,%function
fast: bx lr
.size fast, .-fast
.section .text.helper,"ax",%progbits
.type helper,%function
helper: mov r3, #0
bx lr
.size helper, .-helper
'''

    def assemble(source):
        subprocess.run([str(prefix) + 'as', '-mcpu=mpcore', '-o', incoming, '-'],
                       input=source, text=True, check=True)

    assemble(asm)
    saved = incoming.read_bytes()
    try:
        retarget(incoming, 'emit', 'old', 'fast', 4)
    except ValueError as error:
        assert 'has 3 calls' in str(error), error
    else:
        raise AssertionError('Wrong call count accepted')
    assert incoming.read_bytes() == saved

    def caller_bytes():
        subprocess.run([str(prefix) + 'objcopy', '-O', 'binary', '-j', '.text.emit', incoming, caller],
                       check=True)
        return caller.read_bytes()

    before = caller_bytes()
    retarget(incoming, 'emit', 'old', 'fast', 3)
    assert caller_bytes() == before
    dump = subprocess.check_output([str(prefix) + 'readelf', '-rW', incoming], text=True)
    sections = dump.split('Relocation section')
    scoped = next(s for s in sections if s.startswith(" '.rel.text.emit'"))
    other = next(s for s in sections if s.startswith(" '.rel.text.other'"))
    assert sum(line.rstrip().endswith(' fast') for line in scoped.splitlines()) == 3
    assert sum(line.rstrip().endswith(' old') for line in other.splitlines()) == 1

    for body, clobber in [('mov r1, #0\nbx lr', 'r1'),
                          ('str r0, [r12], #4\nbx lr', 'r12'),
                          ('bl helper\nbx lr', 'r3'),
                          ('cmp r0, #0\nbx lr', 'NZCV')]:
        assemble(asm.replace('fast: bx lr', 'fast: ' + body))
        saved = incoming.read_bytes()
        try:
            retarget(incoming, 'emit', 'old', 'fast', 3)
        except ValueError as error:
            assert f'clobbers extra registers: {clobber}' in str(error), error
        else:
            raise AssertionError(f'New clobber {clobber} accepted')
        assert incoming.read_bytes() == saved

    assemble(asm.replace('fast: bx lr', 'fast: blx r3\nbx lr'))
    try:
        retarget(incoming, 'emit', 'old', 'fast', 3)
    except ValueError as error:
        assert 'clobbers extra registers: GE, NZCV, VFP' in str(error), error
    else:
        raise AssertionError('An indirect call widened the original clobber set')

    assemble(asm.replace('old: bx lr', 'old: blx r3\nbx lr')
                .replace('fast: bx lr', 'fast: blx r2\nbx lr'))
    retarget(incoming, 'emit', 'old', 'fast', 3)

    assemble(asm.replace('old: bx lr', 'old: b helper').replace('fast: bx lr', 'fast: b helper'))
    retarget(incoming, 'emit', 'old', 'fast', 3)

print('PASS ARM calls preserve caller bytes, unrelated relocations and the original clobber set')
