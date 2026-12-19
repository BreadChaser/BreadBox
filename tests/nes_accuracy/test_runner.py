#!/usr/bin/env python3
"""Smoke-test generated homebrew workloads through the production host adapter."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[2]
runner, core = map(Path, sys.argv[1:3])

with tempfile.TemporaryDirectory(prefix="bb-nes-runner-") as temp:
    scratch = Path(temp)
    records = []
    for name, workload in (("mapper0", "basic"), ("sprite-dmc", "sprite-dmc"),
                           ("mmc3-irq", "mmc3-irq"),
                           ("mmc3-sprite-only", "mmc3-sprite-only"),
                           ("frame-irq", "frame-irq"), ("four-screen", "four-screen")):
        rom = scratch / f"{name}.nes"
        command = [sys.executable, root / "systems/nes/tests/make-rom.py", rom]
        if workload != "basic":
            command.append(workload)
        subprocess.run(command, check=True)
        result = subprocess.run(
            [runner, core, rom, "180"], check=True, capture_output=True, text=True
        )
        try:
            record = json.loads(result.stdout.splitlines()[-1])
        except (IndexError, json.JSONDecodeError) as error:
            raise AssertionError(f"bad runner JSON: {result.stdout!r}; {result.stderr!r}") from error
        assert record["frames"] == 180 and record["video_frames"] == 180, record
        assert record["state_bytes"] > 0 and record["ram_bytes"] > 0, record
        assert record["audio_frames"] > 0 and record["audio_nonzero"] > 0, record
        assert record["pixel_hash"] != "0000000000000000", record
        if workload == "frame-irq":
            assert record["save_ram_byte0"] > 0, record
        records.append(record)
        for at in (0, 1, 2, 3, 59, 61, 133):
            for kind in ("av", "states"):
                env = dict(os.environ, NES_RUNNER_STATE_AT=str(at), NES_RUNNER_STATE_FRAMES="600",
                           NES_RUNNER_STATE_KIND=kind)
                check = subprocess.run([runner, core, rom, "1"], capture_output=True, text=True, env=env)
                assert check.returncode == 0 and '"state_check":true' in check.stdout, (
                    f"{name}: state taken at frame {at} did not replay identically after reset ({kind}): "
                    f"{check.stdout!r}\n{check.stderr}")
    assert records[0]["pixel_hash"] != records[1]["pixel_hash"], records
    assert records[0]["audio_hash"] != records[1]["audio_hash"], records

# The two NES 2.0 size encodings describe the same cartridge as iNES.
with tempfile.TemporaryDirectory(prefix="bb-nes20-") as temp:
    original = Path(temp) / "original.nes"
    subprocess.run([sys.executable, root / "systems/nes/tests/make-rom.py", original], check=True)
    raw = original.read_bytes()

    def hashes(path):
        log = subprocess.check_output([runner, core, path, "120"], text=True)
        result = json.loads(log.splitlines()[-1])
        return result["pixel_hash"], result["audio_hash"], result["state_bytes"]

    expected = hashes(original)
    linear = bytearray(raw)
    linear[7] = (linear[7] & 0xf0) | 8
    linear[8:16] = bytes(8)
    exponent = bytearray(linear)
    exponent[4] = (14 + (raw[4] - 1).bit_length()) << 2
    exponent[5] = (13 + (raw[5] - 1).bit_length()) << 2
    exponent[9] = 0xff
    for name, image in (("linear.nes", linear), ("exponent.nes", exponent)):
        path = Path(temp) / name
        path.write_bytes(image)
        assert hashes(path) == expected, name

# MMC3 scanline IRQs for each combination of enabled layers and pattern tables
# (a 5-frame run counts under 256 handler calls at one IRQ per eight lines).
with tempfile.TemporaryDirectory(prefix="bb-nes-mmc3-") as temp:
    def irq_count(workload, pal=False):
        rom = Path(temp) / (workload + (" (Europe)" if pal else "") + ".nes")
        subprocess.run([sys.executable, root / "systems/nes/tests/make-rom.py", rom, workload], check=True)
        out = subprocess.run([runner, core, rom, "5"], check=True, capture_output=True, text=True)
        return json.loads(out.stdout.splitlines()[-1])["save_ram_byte0"]

    full = irq_count("mmc3-irq")
    assert 100 < full < 256, full
    for name in ("mmc3-sprite-only", "mmc3-bg-only", "mmc3-bg-high", "mmc3-sprite-low"):
        assert abs(irq_count(name) - full) <= full // 8, (name, irq_count(name), full)
    assert irq_count("mmc3-same-table") == 0, "both layers on one table must not clock the counter"
    part = irq_count("mmc3-midframe-off")
    assert full // 4 <= part <= full * 11 // 20, ("sprites switched off mid-frame", part, full)

    pal_count = irq_count("mmc3-irq", pal=True)
    assert abs(pal_count - full) <= full // 8, (pal_count, full)
    assert irq_count("mmc3-same-table", pal=True) == 0

# The pulse tone uses timer $080. The CPU clock and elapsed sample count
# therefore predict its pitch separately from picture cadence.
with tempfile.TemporaryDirectory(prefix="bb-nes-pal-") as temp:
    directory = Path(temp)
    ntsc = directory / "tone.nes"
    subprocess.run([sys.executable, root / "systems/nes/tests/make-rom.py", ntsc, "frame-irq"], check=True)
    raw = bytearray(ntsc.read_bytes())
    pal_name = directory / "tone (Europe).nes"
    pal_name.write_bytes(raw)
    pal_header = directory / "tone-pal.nes"
    raw[7] = (raw[7] & 0xf0) | 8
    raw[12] = 1
    pal_header.write_bytes(raw)
    ntsc_header = directory / "tone-conflicting (Europe).nes"
    raw[12] = 0
    ntsc_header.write_bytes(raw)

    def cadence(path, pal, override="Auto"):
        env = dict(os.environ, NES_RUNNER_PITCH="1", NES_RUNNER_REGION=override)
        log = subprocess.check_output([runner, core, path, "240"], text=True, env=env)
        result = json.loads(log.splitlines()[-1])
        assert result["video_frames"] == 240 and result["height"] == (240 if pal else 224), result
        target_fps = 26601712 / (5 * 341 * 312) if pal else 60
        assert abs(result["fps"] - target_fps) < 0.0001, result
        seconds = result["audio_frames"] / result["sample_rate"]
        assert abs(seconds - 240 / target_fps) < 0.03, result
        frequency = (1662607 if pal else 1789773) / (16 * (0x80 + 1))
        assert abs(result["audio_rises"] / seconds - frequency) < 18, result
        return result

    assert cadence(pal_name, True) == cadence(pal_header, True)
    assert cadence(ntsc, False) == cadence(ntsc_header, False)
    assert cadence(ntsc, False) == cadence(pal_header, False, "NTSC")
    assert cadence(pal_name, True) == cadence(ntsc_header, True, "PAL")
    raw[12] = 3
    dendy = directory / "dendy.nes"
    dendy.write_bytes(raw)
    for override in ("Auto", "NTSC", "PAL"):
        refused = subprocess.run([runner, core, dendy, "1"], capture_output=True, text=True,
                                 env=dict(os.environ, NES_RUNNER_REGION=override))
        assert refused.returncode == 1 and "open failed:" in refused.stderr, refused

    # Sprites exercise the fractional CPU boundary in the PPU's scanline loop.
    sprite = directory / "sprite-pal.nes"
    subprocess.run([sys.executable, root / "systems/nes/tests/make-rom.py", sprite, "sprite-dmc"], check=True)
    rom = bytearray(sprite.read_bytes())
    rom[9] |= 1
    sprite.write_bytes(rom)
    log = subprocess.check_output([runner, core, sprite, "240"], text=True, timeout=20)
    result = json.loads(log.splitlines()[-1])
    assert result["video_frames"] == 240 and result["height"] == 240 and result["audio_nonzero"], result
    env = dict(os.environ, NES_RUNNER_STATE_AT="61", NES_RUNNER_STATE_FRAMES="180")
    result = subprocess.check_output([runner, core, pal_header, "1"], text=True, env=env)
    assert json.loads(result.splitlines()[-1])["state_check"], result
    def save(path, target):
        log = subprocess.check_output([runner, core, path, "180"], text=True,
                                      env=dict(os.environ, NES_RUNNER_STATE_OUT=str(target)))
        return json.loads(log.splitlines()[-1])

    def recall(path, source, refusal=False):
        env = dict(os.environ, NES_RUNNER_STATE_IN=str(source))
        if refusal:
            env["NES_RUNNER_EXPECT_REGION_REFUSAL"] = "1"
        log = subprocess.check_output([runner, core, path, "1"], text=True, env=env)
        return json.loads(log.splitlines()[-1])

    ntsc_state = directory / "ntsc.sta"
    pal_state = directory / "pal.sta"
    saved = save(ntsc, ntsc_state)["save_ram_byte0"]
    save(pal_name, pal_state)
    for path, opposite in ((ntsc, pal_state), (pal_name, ntsc_state)):
        assert recall(path, opposite, refusal=True)["frames"] == 1
        without_audio = bytearray(opposite.read_bytes())
        audio = without_audio.index(b"gend") + 8
        without_audio[audio:audio + 4] = bytes(4)
        copy = directory / "without-audio.sta"
        copy.write_bytes(without_audio)
        assert recall(path, copy, refusal=True)["frames"] == 1

    # The pre-PAL builds had no region marker. Preserve their timing migration.
    old_timing = bytearray(ntsc_state.read_bytes())
    assert old_timing[8:12] == b"TIME" and old_timing[19] & 0x20
    old_timing[19] &= ~0x20
    postcard = directory / "older-timing.sta"
    postcard.write_bytes(old_timing)
    resumed = recall(pal_name, postcard)
    assert saved > 100 and (resumed["save_ram_byte0"] - saved) % 256 <= 2 and resumed["height"] == 240


# A real OAM DMA extending beyond the old timestamp ceiling must round-trip.
with tempfile.TemporaryDirectory(prefix="bb-nes-dma-") as temp:
    for suffix, old_cap in (("", 1000), (" (Europe)", 5333)):
        rom = Path(temp) / f"dma{suffix}.nes"
        subprocess.run([sys.executable, root / "systems/nes/tests/make-rom.py", rom, "oam-dma"], check=True)
        state = Path(temp) / "dma.sta"
        for frame in range(3, 60):
            subprocess.run([runner, core, rom, str(frame)], check=True, capture_output=True,
                           env=dict(os.environ, NES_RUNNER_STATE_OUT=str(state)))
            data = state.read_bytes()
            assert data[8:12] == b"TIME"
            if int.from_bytes(data[16:18], "little") // 5 > old_cap:
                env = dict(os.environ, NES_RUNNER_STATE_AT=str(frame), NES_RUNNER_STATE_FRAMES="8")
                result = subprocess.check_output([runner, core, rom, "1"], text=True, env=env)
                assert json.loads(result.splitlines()[-1])["state_check"], result
                break
        else:
            raise AssertionError(f"{rom.name}: OAM DMA never crossed the previous timestamp ceiling")


# $4017 = $40 (frame IRQ off): the saved frame sequencer step is 0..3 with no stray flag in bit 2
with tempfile.TemporaryDirectory(prefix="bb-nes-apu-") as temp:
    rom = Path(temp) / "irqoff.nes"
    subprocess.run([sys.executable, root / "systems/nes/tests/make-rom.py", rom, "frame-irq-off"], check=True)
    out = Path(temp) / "state.bin"
    env = dict(os.environ, NES_RUNNER_STATE_OUT=str(out))
    subprocess.run([runner, core, rom, "40"], check=True, capture_output=True, env=env)
    data = out.read_bytes()
    apur = data.index(b"APUR") + 8
    assert data[apur + 0x18] < 4, f"APU frame step carries a stray flag: {data[apur + 0x18]:#x}"   # apu_t.frame_step

# Cheat effects seen by a running program (raw RAM and Game Genie ROM patches).
LETTERS = "APZLGITYEOXUKSVN"


def genie(address, value, compare=None):
    n = [0] * 6
    n[0] = (value & 7) | ((value >> 4) & 8)
    n[1] = ((value >> 4) & 7) | ((address >> 4) & 8)
    n[2] = (address >> 4) & 7
    n[3] = ((address >> 12) & 7) | (address & 8)
    n[4] = (address & 7) | ((address >> 8) & 8)
    n[5] = ((address >> 8) & 7) | (value & 8)
    if compare is not None:
        n[2] |= 8
        n[5] = (n[5] & 7) | (compare & 8)
        n += [(compare & 7) | ((compare >> 4) & 8), ((compare >> 4) & 7) | (value & 8)]
    return "".join(LETTERS[v] for v in n)


with tempfile.TemporaryDirectory(prefix="bb-nes-cheat-") as temp:
    rom = Path(temp) / "cheat.nes"
    subprocess.run([sys.executable, root / "systems/nes/tests/make-rom.py", rom, "cheat-probe"], check=True)

    def probe(*codes):
        env = dict(os.environ)
        for index, code in enumerate(codes):
            env[f"NES_RUNNER_CHEAT{index}"] = code
        out = subprocess.run([runner, core, rom, "30"], check=True, capture_output=True, text=True, env=env)
        sram = json.loads(out.stdout.splitlines()[-1])["sram"]
        return int(sram[2:4], 16), int(sram[4:6], 16)  # RAM $10 copy, PRG $8100 copy

    assert probe() == (0xFF, 0x11), probe()
    assert probe("0010:7F") == (0x7F, 0x11)
    assert probe(genie(0x8100, 0xA5)) == (0xFF, 0xA5), (genie(0x8100, 0xA5), probe(genie(0x8100, 0xA5)))
    assert probe("0010:3C", genie(0x8100, 0x42)) == (0x3C, 0x42)
    assert probe("0010:12+" + genie(0x8100, 0x99)) == (0x12, 0x99), (genie(0x8100, 0x99), probe("0010:12+" + genie(0x8100, 0x99)))
    assert probe(genie(0x8100, 0xA5, 0x11)) == (0xFF, 0xA5)
    assert probe(genie(0x8100, 0xA5, 0x12)) == (0xFF, 0x11)
    assert probe("SZAAAPPP") == (0xFF, 0x11)  # an eight-letter code without the compare flag

# Game Genie on UxROM: a patch for $8100 reaches the bank that is switched in there, not only the first
with tempfile.TemporaryDirectory(prefix="bb-nes-uxrom-") as temp:
    rom = Path(temp) / "uxrom.nes"
    subprocess.run([sys.executable, root / "systems/nes/tests/make-rom.py", rom, "cheat-probe-uxrom"], check=True)
    def ux(*codes):
        env = dict(os.environ)
        for index, code in enumerate(codes):
            env[f"NES_RUNNER_CHEAT{index}"] = code
        out = subprocess.run([runner, core, rom, "30"], check=True, capture_output=True, text=True, env=env)
        return int(json.loads(out.stdout.splitlines()[-1])["sram"][4:6], 16)
    assert ux() == 0x33
    assert ux(genie(0x8100, 0xA5)) == 0xA5


def bank_cheat_cart(path, mapper, bank_size, register):
    # Run at $E000. MMC2/MMC4 keep it fixed. AxROM switches the whole window,
    # so the same test program and reset vector appear in both 32 KiB banks.
    program = bytes([
        0x78, 0xA9, 1, 0x8D, 0, register >> 8,         # SEI; select bank 1
        0xAD, 0, 0x81, 0x85, 0x20,                    # read the patched address
        0xAD, 0, 0xC1, 0x85, 0x21,                    # read an unpatched window
        0x20, 0xFF, 0x87, 0x86, 0x23,                 # JSR $87FF; save the cross-page operand
        0xA9, 0, 0x8D, 0, register >> 8,               # select bank 0
        0xAD, 0, 0x81, 0x85, 0x22,                    # the same address in bank 0
        0x20, 0xFF, 0x87, 0x86, 0x24,                 # read the other bank's operand
        0x4C, 0, 0xE0,                                # repeat
    ])
    prg = bytearray(0x20000 if mapper == 9 else 2 * bank_size)
    for end in (0x8000, 0x10000) if mapper == 7 else (len(prg),):
        prg[end - 0x2000:end - 0x2000 + len(program)] = program
        prg[end - 6:end] = b"\x00\xe0" * 3
    prg[0x100] = 0x11
    prg[bank_size + 0x100] = 0x33
    for bank, operand in enumerate((0x17, 0x39)):
        at = bank * bank_size + 0x7FF
        prg[at:at + 3] = bytes([0xA2, operand, 0x60])  # LDX immediate crosses the page; RTS
    if mapper != 10:  # MMC4 bank 1 is visible simultaneously at $8100 and $C100.
        prg[(14 * bank_size if mapper == 9 else bank_size + 0x4000) + 0x100] = 0x44
    header = b"NES\x1a" + bytes([len(prg) // 0x4000, 1, (mapper & 15) << 4, mapper & 0xF0]) + bytes(8)
    path.write_bytes(header + prg + bytes(8192))


with tempfile.TemporaryDirectory(prefix="bb-nes-cheat-banks-") as temp:
    rom, state = (Path(temp) / name for name in ("banks.nes", "state.bin"))
    for mapper, bank_size, register, fixed in ((9, 8192, 0xA000, 0x44), (10, 16384, 0xA000, 0x33),
                                                (7, 32768, 0x8000, 0x44)):
        bank_cheat_cart(rom, mapper, bank_size, register)
        for code, switched, initial, operand in (
                ("invalid", 0x33, 0x11, 0x39),
                (genie(0x8100, 0xA5), 0xA5, 0xA5, 0x39),
                (genie(0x8100, 0xA5, 0x33), 0xA5, 0x11, 0x39),
                (genie(0x8800, 0x6A, 0x39), 0x33, 0x11, 0x6A)):
            env = dict(os.environ, NES_RUNNER_CHEAT0=code, NES_RUNNER_STATE_OUT=str(state))
            subprocess.run([runner, core, rom, "5"], check=True, capture_output=True, env=env)
            data = state.read_bytes()
            ram = data.index(b"LRAM") + 8
            assert data[ram + 0x20:ram + 0x25] == bytes([switched, fixed, initial, operand, 0x17]), (mapper, code)

print("NES generated mapper-0, sprite+DMC, MMC3 IRQ and sprite-only workloads: PASS")

# In NES 2.0 byte 15 selects an expansion device. The high mapper nibble is still valid.
with tempfile.TemporaryDirectory(prefix="bb-nes-expansion-") as temp:
    rom = Path(temp) / "mapper-69.nes"
    subprocess.run([sys.executable, root / "systems/nes/tests/make-rom.py", rom, "mapper-69"], check=True)
    data = bytearray(rom.read_bytes())
    data[7] |= 8
    snapshots = []
    for device in (0, 1):
        data[15] = device
        rom.write_bytes(data)
        state = rom.with_suffix(".state")
        env = dict(os.environ, NES_RUNNER_STATE_OUT=str(state))
        subprocess.run([runner, core, rom, "5"], env=env, check=True, capture_output=True)
        snapshots.append(state.read_bytes())
    assert snapshots[0] == snapshots[1], "expansion metadata changed the mapper"
