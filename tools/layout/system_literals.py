"""Check accepted literal words against their actual relocations.

Old fingerprints include raw addresses for anonymous constants and can treat a
scalar number as an address inside BSS. The checked byte ranges retain the exact
old fingerprint input across relinking. Every other instruction and relocation
still goes through the ordinary comparison.
"""
import hashlib
import json
from pathlib import Path
import subprocess

import compare


class SystemLiterals:
    def __init__(self, reference='gba-literal-reference.json'):
        path = Path(__file__).with_name(reference)
        self.reference = json.loads(path.read_text())
        self.relocs = {}

    def relocations(self, image):
        if image.path not in self.relocs:
            rows = subprocess.check_output([compare.TOOLS + 'readelf', '-rW', image.path], text=True)
            text = '\n'.join(section for section in rows.split('\n\n')
                             if section.lstrip().startswith(("Relocation section '.rel.text'",
                                                            "Relocation section '.rel.rodata.frontend'")))
            self.relocs[image.path] = {
                int(fields[0], 16): (fields[2], fields[4]) for line in text.splitlines()
                if len(fields := line.split()) >= 5 and fields[2].startswith('R_ARM_')
            }
        return self.relocs[image.path]

    def is_readonly_relocation(self, image, address):
        return self.relocations(image).get(address) == ('R_ARM_ABS32', '.rodata.frontend')

    @staticmethod
    def bytes_at(image, addr, length):
        for base, at, size, name in image.elf['secs']:
            if name == '.rodata.frontend' and base <= addr and addr + length <= base + size:
                start = at + addr - base
                return image.elf['data'][start:start + length]
        return b''

    def words(self, image, fn, addr, fingerprint):
        """Return verified legacy tokens, only for the exact recorded acceptance."""
        entry = self.reference['functions'].get(fn)
        if not entry or entry['fingerprint'] != fingerprint:
            return {}
        tokens = {}
        relocs = self.relocations(image)
        for region in entry['regions']:
            addresses = set()
            for offset, addend in region['words']:
                if not self.is_readonly_relocation(image, addr + offset):
                    raise ValueError(f'{fn}+{offset:#x}: missing read-only relocation')
                addresses.add(compare.word(image.elf, addr + offset) - addend)
            if len(addresses) != 1:
                raise ValueError(f'{fn}: references split a read-only region')
            base = addresses.pop()
            contents = bytearray(self.bytes_at(image, base, region['length']))
            # A read-only struct can contain its own relocations. Bind each
            # pointer to the original target and hash the other bytes.
            for offset, relocation_symbol, target, distance, *text in region.get('pointers', []):
                address = base + offset
                word = int.from_bytes(contents[offset:offset + 4], 'little')
                if target is None:
                    # An unnamed string: bind its exact bytes and terminator.
                    string = text[0].encode() + b'\0'
                    same = (image.locate(word) is None
                            and self.bytes_at(image, word, len(string)) == string)
                else:
                    # Another object can define a local symbol with the same name.
                    # Code targets are tied to this function's pinned group.
                    expected = [addr + distance] if distance is not None else image.elf['syms'].get(target[0])
                    same = image.locate(word) == tuple(target) and expected == [word]
                if relocs.get(address) != ('R_ARM_ABS32', relocation_symbol) or not same:
                    raise ValueError(f'{fn}: read-only region pointer at +{offset:#x} changed')
                contents[offset:offset + 4] = bytes(4)
            if hashlib.sha256(contents).hexdigest() != region['sha256']:
                raise ValueError(f'{fn}: read-only literal bytes changed')
            tokens.update((offset, region['address'] + addend) for offset, addend in region['words'])
        for scalar in entry.get('scalars', []):
            for offset in scalar['offsets']:
                if addr + offset in relocs or compare.word(image.elf, addr + offset) != scalar['word']:
                    raise ValueError(f'{fn}+{offset:#x}: scalar literal changed')
                # A word the accepted fingerprint hashed as a plain number stays one,
                # even when a relink puts a symbol at that address.
                legacy = scalar['legacy_symbol']
                tokens[offset] = scalar['word'] if legacy is None else ('p', tuple(legacy))
        return tokens

    def same_predecrement_base(self, a, b, fn, offset, aa, bb):
        # The compiler starts this loop one word before the actual array and
        # pre-increments before the first load. The word before it is unused.
        if fn != 'gpsp_memory_check_savestate' or offset != 0x1e8:
            return False
        if not self.is_readonly_relocation(a, aa) or not self.is_readonly_relocation(b, bb):
            return False
        target_a = compare.word(a.elf, aa) + 4
        target_b = compare.word(b.elf, bb) + 4
        if a.locate(target_a) != ('dmavars32.0', 0) or b.locate(target_b) != ('dmavars32.0', 0):
            return False
        for offset in range(0, 40, 4):
            xa = compare.word(a.elf, target_a + offset)
            xb = compare.word(b.elf, target_b + offset)
            left = self.bytes_at(a, xa, 16).split(b'\0', 1)[0]
            right = self.bytes_at(b, xb, 16).split(b'\0', 1)[0]
            if not left or left != right:
                return False
        return True
