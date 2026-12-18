"""Retarget named ARM call relocations without changing the compiled caller."""
import os
from pathlib import Path
import re
from struct import Struct, unpack_from, pack_into
import subprocess

ARM32_LITTLE_ENDIAN = b'\x7fELF\x01\x01\x01'
SECTION = Struct('<10I')
SYMBOL = Struct('<IIIBBH')
RELOCATION = Struct('<II')
VOLATILE = {'r0', 'r1', 'r2', 'r3', 'r12', 'NZCV', 'VFP', 'GE'}
CONDITION = r'(?:eq|ne|cs|cc|hs|lo|mi|pl|vs|vc|hi|ls|ge|lt|gt|le|al)?'
ALU = r'(?:adc|add|and|asr|bic|clz|eor|lsl|lsr|mla|mov|mul|mvn|orr|ror|rsb|sbc|sub|sxtb|sxth|uxtb|uxth)'
MEMORY = r'(ldr|str)(?:b|h|sb|sh|d)?'
INSTRUCTION = re.compile(r'^\s*[\da-f]+:\s+[\da-f]{8}\s+(\S+)\s*(.*)$')
CALL = re.compile(r'\bR_ARM_(?:CALL|JUMP24|PC24)\s+(\S+)')


def may_clobber(objdump, path, entry, known, active):
    """Inspect the integer A32 subset used by these local helpers, failing closed."""
    if entry in known:
        return known[entry]
    if entry in active:
        raise ValueError(f'{path.name}: recursive call in {entry}')
    active.add(entry)
    text = subprocess.check_output(
        [objdump, '-drw', '-M', 'reg-names-raw', '--disassemble=' + entry, str(path)], text=True)
    rows = [(row, INSTRUCTION.match(row)) for row in text.splitlines()]
    # A register-indirect call already exposes all AAPCS volatile state.
    # There is no narrower compiler clobber set to infer from this body.
    if any(line and re.fullmatch('blx' + CONDITION, line[1])
           and re.fullmatch(r'r(?:[0-9]|1[0-4])', line[2].split('@', 1)[0].strip())
           for _, line in rows):
        active.remove(entry)
        known[entry] = VOLATILE.copy()
        return known[entry]
    registers = set()
    seen = False
    for row, line in rows:
        if not line:
            continue
        instruction, operands = line.groups()
        if instruction == '.word':  # GNU objdump recognizes ELF literal pools.
            continue
        seen = True
        operand = operands.split('@', 1)[0].strip()
        call = CALL.search(operands)
        if re.fullmatch(r'(?:bl|b)' + CONDITION, instruction):
            if call:
                registers.update(may_clobber(objdump, path, call[1], known, active))
            elif not re.fullmatch('b' + CONDITION, instruction) or not re.search(
                    r'<' + re.escape(entry) + r'(?:\+0x[\da-f]+)?>$', operand):
                raise ValueError(f'{path.name}: unverified branch in {entry}: {row.strip()}')
        elif re.fullmatch('bx' + CONDITION, instruction) and operand == 'r14':
            pass
        elif re.fullmatch(r'(?:cmp|cmn|tst|teq)' + CONDITION, instruction):
            registers.add('NZCV')
        elif re.fullmatch(r'(?:push|pop)' + CONDITION, instruction):
            if instruction.startswith('pop'):
                registers.update(re.findall(r'\br\d+\b', operand))
        elif (memory := re.fullmatch(MEMORY + CONDITION, instruction)):
            first = operand.split(',', 1)[0]
            if memory[1] == 'ldr':
                if first == 'r15':
                    raise ValueError(f'{path.name}: indirect branch in {entry}: {row.strip()}')
                registers.add(first)
                if instruction.startswith('ldrd'):
                    registers.add(f'r{int(first[1:]) + 1}')
            if re.search(r'\]\s*[!,]', operand):
                registers.add(re.search(r'\[(r\d+)', operand)[1])
        elif (alu := re.fullmatch(ALU + r'(s?)' + CONDITION, instruction)):
            first = operand.split(',', 1)[0]
            if first == 'r15':
                raise ValueError(f'{path.name}: indirect branch in {entry}: {row.strip()}')
            registers.add(first)
            if alu[1]:
                registers.add('NZCV')
        else:
            raise ValueError(f'{path.name}: unsupported instruction in {entry}: {row.strip()}')
    if not seen:
        raise ValueError(f'{path.name}: no ARM body for {entry}')
    active.remove(entry)
    known[entry] = registers & VOLATILE
    return known[entry]


def retarget(path, caller, source, target, expected_count, objdump=None):
    data = bytearray(path.read_bytes())
    if not data.startswith(ARM32_LITTLE_ENDIAN) or unpack_from('<H', data, 18)[0] != 40:
        raise ValueError(f'{path.name} must be little-endian ARM ELF32')
    section_start, = unpack_from('<I', data, 32)
    section_size, count, names = unpack_from('<3H', data, 46)
    if section_size != SECTION.size:
        raise ValueError(f'{path.name} has an unexpected section header size')
    sections = [SECTION.unpack_from(data, section_start + i * section_size) for i in range(count)]

    def string(section, offset):
        start = section[4] + offset
        return data[start:data.index(0, start, section[4] + section[5])].decode('ascii')

    relocations = [
        row for row in sections
        if row[1] == 9 and string(sections[names], sections[row[7]][0]) == '.text.' + caller
    ]
    if len(relocations) != 1:
        raise ValueError(f'{path.name} must contain one call relocation section for {caller}')
    rel = relocations[0]
    symbols = sections[rel[6]]
    strings = sections[symbols[6]]
    if symbols[9] != SYMBOL.size or rel[9] != RELOCATION.size:
        raise ValueError(f'{path.name} has unexpected symbol or relocation entry sizes')
    found = {}
    for i in range(symbols[5] // SYMBOL.size):
        name, _, _, kind, _, section = SYMBOL.unpack_from(data, symbols[4] + i * SYMBOL.size)
        if kind & 15 == 2 and 0 < section < count:
            label = string(strings, name)
            if label in (source, target):
                if label in found:
                    raise ValueError(f'{path.name} has duplicate definitions of {label}')
                found[label] = i
    if found.keys() != {source, target}:
        raise ValueError(f'{path.name} is missing an original or replacement function')

    changed = 0
    for pos in range(rel[4], rel[4] + rel[5], RELOCATION.size):
        _, info = RELOCATION.unpack_from(data, pos)
        if info >> 8 != found[source]:
            continue
        kind = info & 255
        if kind not in (28, 29):  # R_ARM_CALL, R_ARM_JUMP24
            raise ValueError(f'{path.name} has a non-call reference to {source} in {caller}')
        pack_into('<I', data, pos + 4, (found[target] << 8) | kind)
        changed += 1
    if changed != expected_count:
        raise ValueError(f'{path.name} has {changed} calls from {caller} to {source}, expected {expected_count}')
    if objdump is None:
        toolchain = Path(os.environ.get('DEVKITARM', '/opt/devkitpro/devkitARM'))
        objdump = toolchain / 'bin/arm-none-eabi-objdump'
    known = {}
    old_registers = may_clobber(objdump, path, source, known, set())
    new_registers = may_clobber(objdump, path, target, known, set())
    if extra := new_registers - old_registers:
        raise ValueError(f'{path.name}: {target} clobbers extra registers: {", ".join(sorted(extra))}')
    path.write_bytes(data)
