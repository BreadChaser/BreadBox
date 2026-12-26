#!/usr/bin/env python3
"""Host test of the Nintendo DS adapter's parts that need no core: header checks, the stand-in core, the touch mapping.

Run by tests/system_conformance (check.py) and alone: python3 systems/nds/tests/conformance.py
Builds into a private temporary directory under the sanitizers. No ROM, BIOS or console.
"""
import os
import resource
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[3]
resource.setrlimit(resource.RLIMIT_CORE, (0, 0))
san = ["-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-fno-omit-frame-pointer"]
# The function table of the loadable image (nds_api.def): each name once, and each one a function the image's sources define.
import re
api = re.findall(r"^NDS_API\((\w+)\)", (root / "systems/nds/nds_api.def").read_text(), re.M)
assert api and len(api) == len(set(api)), "nds_api.def lists a name twice or is empty"
engine = "".join(p.read_text() for d in ("cpu", "core", "jit", "gpu") for p in (root / "systems/nds" / d).glob("*.c"))
missing = [n for n in api if not re.search(r"^[A-Za-z_][\w \t\*]*\b" + n + r"\s*\(", engine, re.M)]
assert not missing, "nds_api.def names functions the engine does not define: %s" % missing
print("nds: image function table PASS (%d functions, each defined once in the engine)" % len(api))

with tempfile.TemporaryDirectory(prefix="bb-nds-") as tmp:
    rom = Path(tmp) / "fixture.nds"
    subprocess.run([sys.executable, root / "systems/nds/tests/make-rom.py", rom], check=True)
    exe = Path(tmp) / "check"
    subprocess.run(["cc", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror", *san, "-Isystems/nds", "-Iinclude/breadbox",
                    "systems/nds/tests/check.c", "systems/nds/nds_header.c", "systems/nds/nds_stub.c", "-o", exe],
                   cwd=root, check=True)
    env = dict(os.environ, ASAN_OPTIONS="detect_leaks=1:halt_on_error=1", UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1")
    subprocess.run([exe, rom], check=True, env=env, timeout=60)

    # The ARM interpreter (systems/nds/cpu): hand-derived unit tests, then the differential against qemu-arm.
    cpu = ["systems/nds/cpu/arm_cpu.c", "systems/nds/cpu/arm_insn.c", "systems/nds/cpu/thumb_insn.c"]
    incl = ["-Isystems/nds/cpu", "-Isystems/nds/tests/cpu"]
    units = Path(tmp) / "units"
    subprocess.run(["cc", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror", *san, *incl, "systems/nds/tests/cpu/units.c", *cpu, "-o", units],
                   cwd=root, check=True)
    subprocess.run([units], check=True, env=env, timeout=120)

    # M3 machine model & CPU 2D renderer unit tests (memory, peripherals, HLE BIOS, PPU).
    core = [
        "systems/nds/nds_header.c",
        "systems/nds/core/nds_cp15.c", "systems/nds/core/nds_vram.c", "systems/nds/core/nds_mem.c",
        "systems/nds/core/nds_cart.c", "systems/nds/core/nds_timer.c", "systems/nds/core/nds_dma.c",
        "systems/nds/core/nds_ipc.c", "systems/nds/core/nds_rtc_spi.c", "systems/nds/core/nds_io.c",
        "systems/nds/core/nds_sched.c", "systems/nds/core/nds_bios.c", "systems/nds/core/nds_ppu.c",
        "systems/nds/core/nds_gpu3d.c", "systems/nds/core/nds_gpu3d_rast.c",
        "systems/nds/core/nds_spu.c", "systems/nds/core/nds_state.c", "systems/nds/core/nds_rewind.c",
        "systems/nds/core/nds_cheats.c",
        "systems/nds/jit/nds_jit_stubs.c", "systems/nds/jit/nds_jit_compile.c", "systems/nds/jit/nds_jit.c",
    ]
    core_incl = ["-Isystems/nds", "-Isystems/nds/cpu", "-Isystems/nds/core", "-Isystems/nds/jit"]
    gpu2d = ["systems/nds/gpu/nds_gpu2d_plan.c", "systems/nds/gpu/nds_gpu2d_sw.c", "systems/nds/gpu/nds_gpu3d_plan.c"]
    # Compile core + cpu + gpu2d once per build config to keep conformance fast.
    obj_dir = Path(tmp) / "obj_san"
    obj_dir.mkdir()
    core_objs = []
    for src in (*core, *cpu):
        obj = obj_dir / (Path(src).stem + ".o")
        subprocess.run(["cc", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror", *san, *core_incl,
                        "-c", src, "-o", obj], cwd=root, check=True)
        core_objs.append(str(obj))
    gpu2d_objs = []
    for src in gpu2d:
        obj = obj_dir / (Path(src).stem + ".o")
        subprocess.run(["cc", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror", *san, *core_incl,
                        "-Isystems/nds/gpu", "-c", src, "-o", obj], cwd=root, check=True)
        gpu2d_objs.append(str(obj))

    for name in ("test_mem", "test_periph", "test_bios", "test_ppu", "test_sched_sync", "test_spu", "test_cheats_ards"):
        tbin = Path(tmp) / name
        subprocess.run(["cc", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror", *san, *core_incl,
                        f"systems/nds/tests/core/{name}.c", *core_objs, "-o", tbin], cwd=root, check=True)
        subprocess.run([tbin], check=True, env=env, timeout=120)

    t3d = Path(tmp) / "test_gpu3d"
    subprocess.run(["cc", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror", *san, *core_incl,
                    "-Isystems/nds/gpu", "systems/nds/tests/core/test_gpu3d.c", *gpu2d_objs, *core_objs, "-o", t3d],
                   cwd=root, check=True)
    subprocess.run([t3d], check=True, env=env, timeout=120)
    tp3d = Path(tmp) / "test_gpu3d_pica"
    subprocess.run(["cc", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror", *san, *core_incl,
                    "-Isystems/nds/gpu", "systems/nds/tests/core/test_gpu3d_pica.c", *gpu2d_objs, *core_objs, "-o", tp3d],
                   cwd=root, check=True)
    subprocess.run([tp3d], check=True, env=env, timeout=120)

    # Save safety (in-flight SPI WEL, 7 backup types, durable pending sidecar + Save History,
    # rewind+postcard+cold-reload, dual-screen thumb, PICA+CPU cadence, verified power cuts).
    save_svc = [
        "systems/nds/nds_pending.c",
        "app/ui/bb_save.c", "app/ui/bb_later.c", "app/ui/older_points.c", "app/ui/battery_seal.c",
        "app/ui/bb_continue_read.c", "app/services/bb_paths.c", "app/ui/postcard_files.c", "app/ui/bb_final.c",
        "app/ui/save_writer.c", "app/ui/safefile.c", "app/ui/history.c",
    ]
    save_incl = ["-Isystems/nds", "-Iapp/ui", "-Iinclude/breadbox", "-Iplatform/3ds", "-Itests/gba_saves"]
    for mode in ("normal", "powercut"):
        extra = ["-DSAFEFILE_TEST", "-Wno-unused-function"] if mode == "powercut" else []
        sdir = Path(tmp) / f"save_{mode}"
        sdir.mkdir()
        sbin = Path(tmp) / f"test_nds_save_safety_{mode}"
        subprocess.run(["cc", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                        "-Wno-misleading-indentation", "-DSAVE_WRITER_TEST", "-DBB_EXPERIMENTAL_NDS=1", *extra, *san, "-pthread",
                        *save_incl, *core_incl,
                        "systems/nds/tests/core/test_nds_save_safety.c", *save_svc, *core_objs, "-lz", "-o", sbin],
                       cwd=root, check=True)
        subprocess.run([sbin, sdir], check=True, env=env, timeout=180)
    tiow = Path(tmp) / "test_io_widths"
    subprocess.run(["cc", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror", *san, *core_incl,
                    "-Isystems/nds/gpu", "systems/nds/tests/core/test_io_widths.c", *gpu2d_objs, *core_objs, "-o", tiow],
                   cwd=root, check=True)
    subprocess.run([tiow], check=True, env=env, timeout=120)

    # End-to-end M3 homebrew test ROM (ARM9 + ARM7, 12-item self-test, dual-screen 2D + frame hash check).
    m3_rom = Path(tmp) / "m3_selftest.nds"
    subprocess.run([sys.executable, root / "systems/nds/tests/rom/build_rom.py", m3_rom], check=True)
    trom = Path(tmp) / "test_rom"
    subprocess.run(["cc", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror", *san, *core_incl,
                    "systems/nds/tests/core/test_rom.c", *core_objs, "-o", trom], cwd=root, check=True)
    subprocess.run([trom, m3_rom], check=True, env=env, timeout=120)
    tstate = Path(tmp) / "test_state_rewind"
    subprocess.run(["cc", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror", *san, *core_incl,
                    "systems/nds/tests/core/test_state_rewind.c", *core_objs, "-o", tstate], cwd=root, check=True)
    subprocess.run([tstate, m3_rom], check=True, env=env, timeout=120)
    trew = Path(tmp) / "test_ds_rewind"
    subprocess.run(["cc", "-std=gnu11", "-O2", "-g", "-Wall", "-Wextra", "-Werror", *san, *core_incl,
                    "systems/nds/tests/core/test_ds_rewind.c", *core_objs, "-o", trew], cwd=root, check=True)
    subprocess.run([trew, m3_rom], check=True, env=env, timeout=180)

    # M4 GPU 2D renderer pixel-exact verification against the M3b CPU 2D oracle + allocation fault injection.
    tg2d = Path(tmp) / "test_gpu2d"
    subprocess.run(["cc", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror", *san, *core_incl,
                    "-Isystems/nds/gpu", "systems/nds/tests/core/test_gpu2d.c", *gpu2d_objs, *core_objs, "-o", tg2d],
                   cwd=root, check=True)
    subprocess.run([tg2d, m3_rom], check=True, env=env, timeout=120)
    tafault = Path(tmp) / "test_alloc_fault"
    subprocess.run(["cc", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                    "-Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc", *core_incl, "-Isystems/nds/gpu",
                    "systems/nds/tests/core/test_alloc_fault.c", *gpu2d, *core, *cpu, "-o", tafault],
                   cwd=root, check=True)
    subprocess.run([tafault], check=True, timeout=120)

    # Permanent 64 freely licensed homebrew boot & GPU 2D/3D parity suite
    # (9 clean-room CC0-1.0 targeted DS feature demos + 55 devkitPro/nds-examples incl. 14 3D).
    hb_roms = []
    demo_dir = Path(tmp) / "cc0_demos"
    r_demos = subprocess.run([sys.executable, root / "systems/nds/tests/homebrew_demos/build_demos.py", demo_dir],
                             check=True, stdout=subprocess.PIPE, text=True, timeout=180)
    hb_roms.extend(line.strip() for line in r_demos.stdout.splitlines() if line.strip())
    dkp_ex = Path("/opt/devkitpro/examples/nds")
    if dkp_ex.is_dir():
        hb_list = [
            "hello_world", "input/Touch_Pad/touch_test", "time/stopwatch", "time/timercallback",
            "time/RealTimeClock", "pxi",
            "Graphics/Printing/print_both_screens", "Graphics/Printing/ansi_console",
            "Graphics/Printing/console_windows", "Graphics/Printing/rotscale_text",
            "Graphics/Printing/custom_font",
            "Graphics/Backgrounds/256_color_bmp", "Graphics/Backgrounds/16bit_color_bmp",
            "Graphics/Backgrounds/all_in_one", "Graphics/Backgrounds/rotation", "Graphics/Backgrounds/Double_Buffer",
            "Graphics/Effects/windows", "Graphics/Ext_Palettes/backgrounds",
            "Graphics/capture/ScreenShot", "Graphics/grit/256colorTilemap",
            "Graphics/Sprites/simple", "Graphics/Sprites/sprite_rotate",
            "Graphics/Sprites/sprite_extended_palettes", "Graphics/Sprites/bitmap_sprites",
            "Graphics/Sprites/fire_and_sprites",
            "Graphics/Sprites/allocation_test", "Graphics/Sprites/animate_simple",
            "audio/maxmod/basic_sound", "audio/maxmod/streaming", "audio/maxmod/audio_modes",
            "audio/maxmod/reverb", "audio/maxmod/song_events_example", "audio/maxmod/song_events_example2",
            "audio/micrecord",
            "card/eeprom", "filesystem/nitrofs/overlays", "filesystem/nitrofs/nitrodir",
            "input/addon", "input/keyboard/keyboard_async", "input/keyboard/keyboard_stdin",
            "templates/combined",
            "Graphics/3D/Simple_Tri", "Graphics/3D/Simple_Quad", "Graphics/3D/Textured_Quad",
            "Graphics/3D/Textured_Cube", "Graphics/3D/Paletted_Cube", "Graphics/3D/Ortho",
            "Graphics/3D/Mixed_Text_3D", "Graphics/3D/Display_List", "Graphics/3D/Display_List_2",
            "Graphics/3D/Toon_Shading", "Graphics/3D/Env_Mapping", "Graphics/3D/BoxTest",
            "Graphics/3D/Picking", "Graphics/3D/3D_Both_Screens",
        ]
        hb_root = Path(tmp) / "hb"
        hb_3d_roms = []
        for ex in hb_list:
            dst = hb_root / ex.replace("/", "_")
            shutil.copytree(dkp_ex / ex, dst)
            subprocess.run(["make", "-C", str(dst)], check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=120)
            roms = sorted(dst.rglob("*.nds"))
            assert roms, f"no .nds built for {ex}"
            hb_roms.append(str(roms[0]))
            if ex.startswith("Graphics/3D/"):
                hb_3d_roms.append(str(roms[0]))
    thb = Path(tmp) / "test_homebrew_boot"
    subprocess.run(["cc", "-std=gnu11", "-O2", "-g", "-Wall", "-Wextra", "-Werror", *san, *core_incl,
                    "-Isystems/nds/gpu", "systems/nds/tests/core/test_homebrew_boot.c", *gpu2d_objs, *core_objs, "-o", thb],
                   cwd=root, check=True)
    subprocess.run([thb, *hb_roms], check=True, env=env, timeout=360)
    if dkp_ex.is_dir() and hb_3d_roms:
        subprocess.run([tp3d, *hb_3d_roms], check=True, env=env, timeout=240)
        tg3ds = Path(tmp) / "test_gpu3d_state"
        subprocess.run(["cc", "-std=gnu11", "-O2", "-pthread", "-Wall", "-Wextra", "-Werror", *core_incl,
                        "systems/nds/tests/core/test_gpu3d_state.c", *core, *cpu, "-o", tg3ds],
                       cwd=root, check=True)
        jobs = str(min(12, os.cpu_count() or 4))
        subprocess.run([tg3ds, "--points", "50", "--frames", "600", "--jobs", jobs, *hb_3d_roms],
                       check=True, timeout=1200)
    qemu = os.environ.get("BB_QEMU_ARM") or shutil.which("qemu-arm") or shutil.which("qemu-arm-static")
    cross = next((c for c in (os.environ.get("BB_ARM_CC"), shutil.which("arm-linux-gnueabihf-gcc"), shutil.which("arm-none-linux-gnueabihf-gcc")) if c), None)
    if os.environ.get("BB_NDS_SKIP_QEMU") == "1":
        print("nds: differential against qemu-arm SKIPPED (BB_NDS_SKIP_QEMU=1)")
    elif not (qemu and cross):
        sys.exit("nds: the CPU differential needs qemu-arm and an ARM Linux cross compiler (set BB_NDS_SKIP_QEMU=1 to skip it)")
    else:
        runner = Path(tmp) / "diff_runner"
        subprocess.run([cross, "-O1", "-marm", "-march=armv5te", "-mfloat-abi=soft", "-nostdlib", "-static", "-fno-pie", "-no-pie",
                        "-ffreestanding", "-fno-stack-protector", "-Wall", "-Wextra", *incl, "systems/nds/tests/cpu/diff_runner.c", "-o", runner],
                       cwd=root, check=True)
        check = Path(tmp) / "diff_check"
        subprocess.run(["cc", "-std=gnu11", "-O1", "-g", "-Wall", "-Wextra", "-Werror", *san, *incl, "systems/nds/tests/cpu/diff_check.c", *cpu, "-o", check],
                       cwd=root, check=True)
        for seed in (1, 2):
            vectors, results = Path(tmp) / f"vec{seed}.bin", Path(tmp) / f"res{seed}.bin"
            subprocess.run([sys.executable, root / "systems/nds/tests/cpu/diff_gen.py", vectors, "30000", str(seed)], check=True)
            subprocess.run([qemu, "-cpu", "arm926", runner, vectors, results], check=True, timeout=300)
            subprocess.run([check, vectors, results], check=True, env=env, timeout=300)

        # M5 ARM-on-ARM block recompiler lockstep proof + safety/boundary probes under qemu-arm (ARMv6K codegen).
        bench_rom = Path(tmp) / "m5_cpubench.nds"
        subprocess.run([sys.executable, root / "systems/nds/tests/bench/build_bench_rom.py", bench_rom], check=True)
        jit_bin = Path(tmp) / "test_jit_lockstep"
        subprocess.run([cross, "-std=gnu11", "-O2", "-marm", "-march=armv6k", "-mfpu=vfp", "-static",
                        "-Wall", "-Wextra", "-Werror", *core_incl,
                        "systems/nds/tests/jit/test_jit_lockstep.c", *core, *cpu, "-o", jit_bin],
                       cwd=root, check=True)
        subprocess.run([qemu, jit_bin, m3_rom, bench_rom], check=True, timeout=300)
        safety_bin = Path(tmp) / "test_jit_safety"
        subprocess.run([cross, "-std=gnu11", "-O2", "-marm", "-march=armv6k", "-mfpu=vfp", "-static",
                        "-Wall", "-Wextra", "-Werror", *core_incl,
                        "systems/nds/tests/jit/test_jit_safety.c", *core, *cpu, "-o", safety_bin],
                       cwd=root, check=True)
        subprocess.run([qemu, safety_bin], check=True, timeout=300)
        icache_bin = Path(tmp) / "test_jit_icache"
        subprocess.run([cross, "-std=gnu11", "-O2", "-marm", "-march=armv6k", "-mfpu=vfp", "-static",
                        "-DNDS_JIT_ICACHE_TEST", "-Wall", "-Wextra", "-Werror", *core_incl,
                        "systems/nds/tests/jit/test_jit_icache.c", *core, *cpu, "-o", icache_bin],
                       cwd=root, check=True)
        subprocess.run([qemu, icache_bin, m3_rom, bench_rom], check=True, timeout=300)
        arm_afault = Path(tmp) / "test_alloc_fault_arm"
        subprocess.run([cross, "-std=gnu11", "-O2", "-marm", "-march=armv6k", "-mfpu=vfp", "-static",
                        "-Wall", "-Wextra", "-Werror", "-Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc",
                        *core_incl, "-Isystems/nds/gpu",
                        "systems/nds/tests/core/test_alloc_fault.c", *gpu2d, *core, *cpu, "-o", arm_afault],
                       cwd=root, check=True)
        subprocess.run([qemu, arm_afault], check=True, timeout=120)
        arm_rew = Path(tmp) / "test_ds_rewind_arm"
        subprocess.run([cross, "-std=gnu11", "-O2", "-marm", "-march=armv6k", "-mfpu=vfp", "-static",
                        "-Wall", "-Wextra", "-Werror", *core_incl,
                        "systems/nds/tests/core/test_ds_rewind.c", *core, *cpu, "-o", arm_rew],
                       cwd=root, check=True)
        subprocess.run([qemu, arm_rew, m3_rom], check=True, timeout=180)
        arm_sched = Path(tmp) / "test_sched_sync_arm"
        subprocess.run([cross, "-std=gnu11", "-O2", "-marm", "-march=armv6k", "-mfpu=vfp", "-static",
                        "-Wall", "-Wextra", "-Werror", *core_incl,
                        "systems/nds/tests/core/test_sched_sync.c", *core, *cpu, "-o", arm_sched],
                       cwd=root, check=True)
        subprocess.run([qemu, arm_sched], check=True, timeout=180)
