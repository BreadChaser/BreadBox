#!/usr/bin/env python3
"""Attribute QEMU ARMv6K cachesim output to SNES components using nm symbol ranges."""
# GPL-2.0-or-later.
import bisect
import subprocess
import sys
from pathlib import Path

LIBC_PREFIXES = (
    "__aeabi_", "__div", "__udiv", "__gnu_", "__libc_", "__GI_", "_IO_",
    "memcpy", "memset", "memmove", "memcmp", "memchr", "strlen", "strcmp",
    "strncmp", "strcpy", "strncpy", "malloc", "calloc", "realloc", "free",
    "pthread_", "sem_", "clock_", "gettimeofday", "fwrite", "fread", "fprintf",
    "vfprintf", "printf", "snprintf", "vsnprintf", "fflush", "sysmalloc",
    "_int_malloc", "_int_free", "brk", "sbrk", "mmap", "munmap", "syscall",
    "__tls_", "__cxa_", "_Unwind_", "std::", "operator new", "operator delete",
    "_dl_", "__gxx_", "__gcc_", "__ashl", "__lshr", "__mul", "__add", "__sub",
    "sin", "cos", "floor", "ceil", "round", "pow", "exp", "log", "sqrt",
    "qsort", "bsearch", "abort", "exit", "_exit", "raise", "sig", "fopen", "fclose",
    "fseek", "ftell", "rewind", "read", "write", "open", "close", "lseek", "fstat",
    "__arm_", "__vfp_", "__sync_", "__atomic_",
)


def load_symbols(elf_path, nm_bin="arm-linux-gnueabihf-nm"):
    out = subprocess.check_output([nm_bin, "-S", "-n", "-C", str(elf_path)], text=True)
    starts = []
    ends = []
    names = []
    for line in out.splitlines():
        parts = line.split(None, 3)
        if len(parts) < 4:
            continue
        # nm -S: either "addr size type name" (4 parts) or "addr type name" (3 parts, no size)
        if parts[2] in ("T", "t", "W", "w", "i"):
            addr = int(parts[0], 16)
            size = int(parts[1], 16)
            name = parts[3]
            if size <= 0:
                continue
            starts.append(addr)
            ends.append(addr + size)
            names.append(name)
    return starts, ends, names


def classify(sym):
    if not sym:
        return "unattrib"
    s = sym
    if any(k in s for k in ("SA1CPU", "CART_SA1", "SuperFX", "SFX_", "DSP1", "DSP2", "OBC1", "SRTC", "CX4", "SDD1", "CART_")):
        return "chip"
    if any(k in s for k in ("PPU_ST", "PPU_MT", "PPU_", "DrawBG", "DrawMODE7", "DrawSprites", "RenderLine",
                            "MixLayers", "MixMainSub", "DoWindow", "DoXMosaic", "ApplyBrightness", "FetchSprite",
                            "bb_snes_")):
        return "ppu"
    if any(k in s for k in ("APU_", "DSP_", "OwlResampler", "SPC_", "SPC700", "SoundBuf",
                            "bb_spc700_", "bb_dsp_", "::V3(", "::V4(", "::V3a(", "::V3b(", "::V3c(",
                            "::VoiceAccum(", "::TickTimer(", "::RunADSR(", "::RunFIR(")):
        return "apu"
    if any(k in s for k in ("bb_cpu65816_", "CPU_Run", "CPU_Misc", "RunDMA", "EventHandler", "SetHandlers", "WRAM", "OBRead", "OBWrite",
                            "SNES_", "Read_", "Write_", "ICRegs", "MDFN_IEN_SNES_FAUST")):
        return "cpu65816"
    if s.startswith(LIBC_PREFIXES) or any(k in s for k in ("__memcpy", "__memset", "__memmove", "__pthread", "_pthread")):
        return "libc"
    if any(k in s for k in ("retro_", "env_cb", "video_cb", "audio_cb", "audio_batch_cb", "input_", "main",
                            "Mednafen::", "MDFN_", "crc32", "fnv_update", "bb_snes_gpu_proto_")):
        return "glue"
    return "unattrib"


def lookup_sym(pc, starts, ends, names):
    idx = bisect.bisect_right(starts, pc) - 1
    if idx >= 0 and pc < ends[idx]:
        return names[idx]
    return ""


def classify_apu_sub(sym):
    if any(k in sym for k in ("bb_spc700_", "SPC700", "SPC_Read", "SPC_Write", "APU_Update", "MainCPU_APUIO")):
        return "spc700"
    if any(k in sym for k in ("OwlResampler", "OwlBuffer")):
        return "resamp"
    return "dsp"


def parse_trace(path, starts, ends, names):
    cats = ("cpu65816", "ppu", "apu", "chip", "glue", "libc", "unattrib")
    totals = {k: [0, 0, 0, 0] for k in cats}
    by_sym = {}
    apu_by_sym = {}
    for line in Path(path).read_text().splitlines():
        p = line.split()
        if len(p) < 6:
            continue
        pc = int(p[0], 16)
        insns = int(p[1]) * int(p[2])
        imiss = int(p[3])
        rmiss = int(p[4])
        wmiss = int(p[5])
        sym = lookup_sym(pc, starts, ends, names)
        cat = classify(sym)
        t = totals[cat]
        t[0] += insns
        t[1] += imiss
        t[2] += rmiss
        t[3] += wmiss
        if cat == "ppu":
            s = by_sym.get(sym)
            if s is None:
                by_sym[sym] = [insns, imiss, rmiss, wmiss]
            else:
                s[0] += insns
                s[1] += imiss
                s[2] += rmiss
                s[3] += wmiss
        elif cat == "apu":
            s = apu_by_sym.get(sym)
            if s is None:
                apu_by_sym[sym] = [insns, imiss, rmiss, wmiss]
            else:
                s[0] += insns
                s[1] += imiss
                s[2] += rmiss
                s[3] += wmiss
    return totals, by_sym, apu_by_sym


def main():
    args = sys.argv[1:]
    top_ppu = 0
    top_apu = 0
    while len(args) >= 2 and args[0] in ("--top-ppu", "--top-apu"):
        if args[0] == "--top-ppu":
            top_ppu = int(args[1])
        else:
            top_apu = int(args[1])
        args = args[2:]
    elf = Path(args[0])
    warm = Path(args[1])
    full = Path(args[2])
    steady_frames = int(args[3])
    label = args[4]
    starts, ends, names = load_symbols(elf)
    t0, s0, a0 = parse_trace(warm, starts, ends, names)
    t1, s1, a1 = parse_trace(full, starts, ends, names)
    cats = ("cpu65816", "ppu", "apu", "chip", "glue", "libc", "unattrib")
    tot_i = tot_im = tot_rm = tot_wm = 0
    parts = {}
    for c in cats:
        di = max(0, t1[c][0] - t0[c][0]) / steady_frames
        dim = max(0, t1[c][1] - t0[c][1]) / steady_frames
        drm = max(0, t1[c][2] - t0[c][2]) / steady_frames
        dwm = max(0, t1[c][3] - t0[c][3]) / steady_frames
        parts[c] = (di, dim, drm, dwm)
        tot_i += di
        tot_im += dim
        tot_rm += drm
        tot_wm += dwm
    unattrib_pct = (100.0 * parts["unattrib"][0] / tot_i) if tot_i > 0 else 0.0
    print(
        f"D0 {label:22s} total={tot_i/1e6:6.3f}M "
        f"65816={parts['cpu65816'][0]/1e6:5.3f}M ppu={parts['ppu'][0]/1e6:5.3f}M "
        f"apu={parts['apu'][0]/1e6:5.3f}M chip={parts['chip'][0]/1e6:5.3f}M "
        f"glue={parts['glue'][0]/1e6:5.3f}M libc={parts['libc'][0]/1e6:5.3f}M "
        f"unattrib={parts['unattrib'][0]/1e6:5.3f}M({unattrib_pct:4.2f}%) "
        f"imiss={tot_im/1e3:6.1f}k rmiss={tot_rm/1e3:6.1f}k wmiss={tot_wm/1e3:5.1f}k"
    )
    if top_ppu > 0:
        rows = []
        for sym, v1 in s1.items():
            v0 = s0.get(sym, (0, 0, 0, 0))
            di = max(0, v1[0] - v0[0]) / steady_frames
            dim = max(0, v1[1] - v0[1]) / steady_frames
            drm = max(0, v1[2] - v0[2]) / steady_frames
            dwm = max(0, v1[3] - v0[3]) / steady_frames
            if di > 0:
                rows.append((di, dim, drm, dwm, sym))
        rows.sort(reverse=True)
        for rank, (di, dim, drm, dwm, sym) in enumerate(rows[:top_ppu], 1):
            print(f"  PPU#{rank:2d} {di/1e6:6.3f}M im={dim/1e3:5.1f}k rm={drm/1e3:5.1f}k wm={dwm/1e3:5.1f}k  {sym}")
    if top_apu > 0:
        sub = {"spc700": 0.0, "dsp": 0.0, "resamp": 0.0}
        rows = []
        for sym, v1 in a1.items():
            v0 = a0.get(sym, (0, 0, 0, 0))
            di = max(0, v1[0] - v0[0]) / steady_frames
            dim = max(0, v1[1] - v0[1]) / steady_frames
            drm = max(0, v1[2] - v0[2]) / steady_frames
            dwm = max(0, v1[3] - v0[3]) / steady_frames
            if di > 0:
                sub[classify_apu_sub(sym)] += di
                rows.append((di, dim, drm, dwm, sym))
        print(f"  APU split: spc700={sub['spc700']/1e6:.3f}M dsp={sub['dsp']/1e6:.3f}M resamp={sub['resamp']/1e6:.3f}M")
        rows.sort(reverse=True)
        for rank, (di, dim, drm, dwm, sym) in enumerate(rows[:top_apu], 1):
            print(f"  APU#{rank:2d} {di/1e6:6.3f}M im={dim/1e3:5.1f}k rm={drm/1e3:5.1f}k wm={dwm/1e3:5.1f}k  {sym}")
    if unattrib_pct > 1.0:
        print(f"ERROR: unattributed instructions {unattrib_pct:.2f}% > 1.0% on {label}", file=sys.stderr)
        sys.exit(1)


if __name__ == "__main__":
    main()
