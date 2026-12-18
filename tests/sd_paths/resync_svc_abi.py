#!/usr/bin/env python3
"""Compiled ARM -Oz IPA-RA ABI regression test for bb_resync_ms_now (svc 0x28).

Real 3DS Kernel11 `svc 0x28` (svcGetSystemTick) clobbers AAPCS scratch registers
r2, r3, and r12 (e.g. SVC-mode CPSR 0x60000013 in r2 and 0 in r3), whereas
Citra/Azahar HLE preserves them. Compiles app/services/bb_resync_cache.c with
the real resident-module ARM -Oz flags and verifies from the disassembled object
that no caller of bb_resync_ms_now reads r2, r3, or r12 before overwriting it.
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

REPO = Path(__file__).resolve().parents[2]
ARM_SCRATCH = ("r2", "r3", "r12")
REG_RE = re.compile(r"\b(r1[0-5]|r[0-9]|sp|lr|pc|ip|sl|fp)\b")


def find_arm_tool(name: str) -> str | None:
    found = shutil.which(name)
    if found:
        return found
    dkp = Path("/opt/devkitpro/devkitARM/bin") / name
    return str(dkp) if dkp.is_file() and os.access(dkp, os.X_OK) else None


def regs_read_written(mnemonic: str, ops: str) -> tuple[set[str], set[str]]:
    """Conservative ARM register read/write analysis for instructions after `bl bb_resync_ms_now`."""
    mn = mnemonic.lower()
    base = re.sub(r"(eq|ne|cs|hs|cc|lo|mi|pl|vs|vc|hi|ls|ge|lt|gt|le|al)$", "", mn)
    if base.endswith("s") and base not in ("ldrs", "strs", "cps", "mrs", "bls"):
        base = base[:-1]
    ops_norm = re.sub(r"\bip\b", "r12", ops)

    if base in ("b", "bl"):
        return set(), set()
    if base in ("bx", "blx"):
        return set(REG_RE.findall(ops_norm)), set()
    if base in ("cmp", "cmn", "tst", "teq"):
        return set(REG_RE.findall(ops_norm)), set()
    if base in ("str", "strb", "strh", "strd"):
        reads = set(REG_RE.findall(ops_norm))
        if base == "strd":
            first = REG_RE.search(ops_norm)
            if first and first.group(1).startswith("r"):
                n = int(first.group(1)[1:])
                reads.add(f"r{n + 1}")
        return reads, set()
    if base in ("stm", "stmdb", "stmia", "stmib", "stmda", "push"):
        return set(REG_RE.findall(ops_norm)), set()
    if base in ("ldm", "ldmia", "ldmdb", "pop"):
        parts = ops_norm.split(",", 1)
        reads = set(REG_RE.findall(parts[0])) if "{" not in parts[0] else set()
        writes = set(REG_RE.findall(parts[1] if len(parts) > 1 else parts[0]))
        return reads, writes

    parts = ops_norm.split(",", 1)
    if not parts:
        return set(), set()
    dst = set(REG_RE.findall(parts[0]))
    src = set(REG_RE.findall(parts[1])) if len(parts) > 1 else set()
    if base == "ldrd" and dst:
        r = next(iter(dst))
        if r.startswith("r"):
            dst.add(f"r{int(r[1:]) + 1}")
    cond_only = mn != base and not (mn.endswith("s") and mn[:-1] == base)
    return src, (set() if cond_only else dst)


def check_arm_ipara_clobbers() -> list[str]:
    gcc = find_arm_tool("arm-none-eabi-gcc")
    objdump = find_arm_tool("arm-none-eabi-objdump")
    if not gcc or not objdump:
        print("SKIP: arm-none-eabi-gcc not found; skipping ARM IPA-RA disassembly check")
        return []
    errors: list[str] = []
    with tempfile.TemporaryDirectory(prefix="resync-abi-") as td:
        obj = Path(td) / "bb_resync_cache.o"
        cmd = [
            gcc,
            "-march=armv6k", "-mtune=mpcore", "-mfloat-abi=hard", "-marm", "-mfpu=vfp",
            "-Oz", "-c",
            "-DBB_NEW_GAME_FOLDERS=1", "-DBB_DEV_RESYNC_LOG=1", "-DBB_RESIDENT_MODULE_BUILD=1",
            "-I", str(REPO / "include/breadbox"),
            "-I", str(REPO / "app/services"),
            "-I", str(REPO / "app/ui"),
            "-I", str(REPO / "platform/3ds"),
            "-I", str(REPO / "modules/resident"),
            "-I", str(REPO / "systems/gba"),
            "-I", str(REPO / "systems/common"),
            "-I", str(REPO / "systems/nes"),
            "-I", str(REPO / "systems/gb"),
            "-I", str(REPO / "systems/ps1"),
            "-I", "/opt/devkitpro/libctru/include",
            "-I", "/opt/devkitpro/portlibs/3ds/include",
            str(REPO / "app/services/bb_resync_cache.c"),
            "-o", str(obj),
        ]
        res = subprocess.run(cmd, capture_output=True, text=True)
        if res.returncode != 0:
            return [f"arm-none-eabi-gcc failed compiling bb_resync_cache.c:\n{res.stderr}"]
        dis = subprocess.check_output([objdump, "-d", str(obj)], text=True)

    cur_fn = "<unknown>"
    func_insns: dict[str, list[tuple[str, str, str]]] = {}
    for line in dis.splitlines():
        fm = re.match(r"^[0-9a-f]+ <([^>]+)>:", line)
        if fm:
            cur_fn = fm.group(1)
            func_insns.setdefault(cur_fn, [])
            continue
        im = re.match(r"^\s*([0-9a-f]+):\s+[0-9a-f]+\s+(\S+)\s*(.*)$", line)
        if im:
            addr, mn, ops = im.group(1), im.group(2), im.group(3).split(";", 1)[0].split("@", 1)[0].strip()
            func_insns.setdefault(cur_fn, []).append((addr, mn, ops))

    call_sites = 0
    for fn, insns in func_insns.items():
        for i, (addr, mn, ops) in enumerate(insns):
            if mn == "bl" and "<bb_resync_ms_now>" in ops:
                call_sites += 1
                live_clobbered = set(ARM_SCRATCH)
                for j in range(i + 1, min(len(insns), i + 24)):
                    naddr, nmn, nops = insns[j]
                    reads, writes = regs_read_written(nmn, nops)
                    bad = sorted(reads & live_clobbered)
                    if bad:
                        errors.append(
                            f"{fn} +{addr} -> +{naddr} ({nmn} {nops}): reads {', '.join(bad)} clobbered by svc 0x28 in bb_resync_ms_now"
                        )
                        live_clobbered -= set(bad)
                    live_clobbered -= writes
                    if not live_clobbered or nmn.startswith(("b", "pop")) or (nmn == "bl"):
                        break
    if call_sites == 0:
        errors.append("no calls to bb_resync_ms_now found in bb_resync_cache.o disassembly")
    return errors


def main() -> int:
    errs = check_arm_ipara_clobbers()
    if errs:
        for e in errs:
            print(f"FAIL: {e}", file=sys.stderr)
        return 1
    print("PASS: resync_svc_abi (ARM -Oz IPA-RA svc 0x28 clobber check)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
