"""Compare the linked ARM instructions with the kernel ACL in the template."""
import pathlib
import re
import struct
import subprocess
import sys

objdump, elf, cia, old_mode = sys.argv[1:]
text = subprocess.check_output([objdump, "-d", elf], text=True)
required = {int(n, 16) for n in re.findall(r"\bsvc\s+0x([0-9a-f]+)", text)}
# Require known CRT heap and IPC calls so a changed objdump listing cannot
# silently make the disassembly half of this check vacuous.
assert {0x01, 0x03, 0x32, 0x38, 0x39, 0x3A} <= required, required
assert not re.search(r"<(?:fsInit|hidInit|archiveMountSdmc)>:", text)

# Check the pinned CRT and libctru too. The whole-ELF SVC scan above also
# covers indirect calls (e.g. the APT worker) and alternate exit branches.
functions = {name: body for name, body in
             re.findall(r"^[0-9a-f]+ <(\w+)>:\n((?:[^\n]+\n)+)", text, re.M)}


def calls(caller, *targets):
    """Require these direct calls or tail branches in link order."""
    edges = re.findall(r"\bb(?:l|lx)?\s+[0-9a-f]+ <(\w+)>", functions[caller])
    remaining = iter(edges)
    for target in targets:
        assert target in remaining, (caller, target, edges)


calls("initSystem", "__libctru_init", "__appInit")
calls("__appInit", "srvInit", "aptInit")
calls("main", "aptSetChainloader", "aptSetChainloaderArgs")
calls("exit", "_exit")
calls("_exit", "__syscall_exit")
calls("__syscall_exit", "__ctru_exit")
calls("__ctru_exit", "__appExit", "__libctru_exit")
calls("__appExit", "aptExit", "srvExit")
calls("aptExit", "svcSignalEvent", "threadJoin", "svcCloseHandle")
calls("threadJoin", "svcWaitSynchronization")
calls("aptSendCommand", "svcSendSyncRequest", "svcCloseHandle", "svcReleaseMutex")
calls("__libctru_exit", "svcControlMemory", "svcControlMemory", "envDestroyHandles",
      "__sync_fini", "svcExitProcess")

# libctru 2.7.0 inlines both jump wrappers. Resolve literal loads to
# their IPC headers and check that each is followed by a send.
apt = functions["aptExit"]
literals = dict(re.findall(r"^\s*([0-9a-f]+):\s+([0-9a-f]+)\s+\.word", apt, re.M))
headers = []
pending = None
for line in apt.splitlines():
    load = re.search(r"\bldr\s+.*\[pc,.*@\s+([0-9a-f]+)", line)
    if load and literals.get(load[1]) in ("00310100", "00320084"):
        assert pending is None
        pending = literals[load[1]]
    if pending and re.search(r"\bbl\s+[0-9a-f]+ <aptSendCommand>", line):
        headers.append(pending)
        pending = None
assert headers == ["00310100", "00320084"], headers

data = pathlib.Path(cia).read_bytes()
header, _, _, certs, ticket, tmd = struct.unpack_from("<IHHIII", data)
content = 0
for section in (header, certs, ticket, tmd):
    content = (content + section + 63) & ~63
assert data[content + 0x100:content + 0x104] == b"NCCH"
exhdr = content + 0x200
# Validate the actual main-thread priority, not makerom's relative RSF value.
priority = data[exhdr + 0x20F]
assert priority == 0x30, f"unexpected shortcut main priority {priority} (expected 48)"
assert data[exhdr + 0x60F] == priority // 2
# ACI flags in order: 804 MHz + L2, New Prod, Old mode + core affinity.
flags = {"64MB": 0x04, "80MB": 0x34}[old_mode]
assert data[exhdr + 0x20C:exhdr + 0x20F] == bytes((3, 1, flags))
assert data[exhdr + 0x60C:exhdr + 0x60F] == bytes((3, 1, flags | 1))
services = [data[p:p + 8].rstrip(b"\0") for p in range(exhdr + 0x250, exhdr + 0x360, 8)]
assert {s for s in services if s} == {b"APT:U", b"am:u"}
acl = set()
for word in struct.unpack_from("<28I", data, exhdr + 0x370):
    if word >> 27 == 0b11110:
        bank = (word >> 24) & 7
        acl.update(bank * 24 + bit for bit in range(24) if word & (1 << bit))
assert required <= acl, f"SVC ACL is missing {sorted(required - acl)}"
