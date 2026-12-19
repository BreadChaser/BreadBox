"""Canonicalize makerom's random, unused fields for the embedded plaintext CIA."""
import hashlib
import pathlib
import struct
import sys

path = pathlib.Path(sys.argv[1])
cia = bytearray(path.read_bytes())
hdr_size, _, _, cert_size, ticket_size, tmd_size = struct.unpack_from("<IHHIII", cia)
align = lambda size: (size + 63) & ~63
ticket = align(hdr_size) + align(cert_size)
tmd = ticket + align(ticket_size)
ncch = tmd + align(tmd_size)
assert (ticket_size, tmd_size) == (0x350, 0xB34) and cia[ncch + 0x100:ncch + 0x104] == b"NCCH"
digest = lambda start, end: hashlib.sha256(cia[start:end]).digest()
cia[ticket + 4:ticket + 260] = b"\xff" * 256
cia[ticket + 0x1BF:ticket + 0x1CF] = bytes(16)
cia[ticket + 0x1D0:ticket + 0x1D8] = cia[ticket + 0x1DC:ticket + 0x1E4]
cia[tmd + 4:tmd + 260] = b"\xff" * 256
cia[tmd + 0xB04:tmd + 0xB08] = cia[tmd + 0xB14:tmd + 0xB18]
cia[tmd + 0x208:tmd + 0x228] = digest(tmd + 0xB04, tmd + 0xB34)
cia[tmd + 0x1E4:tmd + 0x204] = digest(tmd + 0x204, tmd + 0xB04)
path.write_bytes(cia)
