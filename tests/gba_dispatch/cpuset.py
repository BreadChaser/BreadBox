"""The BIOS memory copy and fill (CpuSet) costs the same on the ARM recompiler as on the interpreter,
per memory region and WAITCNT setting (cpuset-cart.S, cpuset.c). The BIOS is a stand-in with the
console BIOS's Thumb CpuSet loop (cpuset-bios.S; the built-in BIOS's CpuSet is ARM code). Each case
counts calls in 4 frames with 0 and with 64 units; the cost per unit is the difference of the cycles
per call, so the harness around it cancels out. What each memory region adds over an IWRAM-only call of
the same kind must agree between the engines within a quarter cycle per unit (trunk's recompiler charged
1 cycle per word whatever the region: 5 less from EWRAM). On the interpreter the cartridge's wait states
must show (WAITCNT 0x4317 cheaper than 0x0000). After a reset and a load of a state saved at WAITCNT 0x4317,
the same calls must count the same."""
import tempfile
from pathlib import Path
import armcore

regions = ['IWRAM copy 32-bit', 'IWRAM copy 16-bit', 'IWRAM fill 32-bit',
           'cartridge WS0 -> IWRAM 32-bit', 'cartridge WS1 -> IWRAM 32-bit', 'cartridge WS2 -> IWRAM 32-bit',
           'cartridge WS0 -> IWRAM 16-bit', 'EWRAM -> IWRAM 32-bit', 'IWRAM -> EWRAM 32-bit',
           'EWRAM -> VRAM 32-bit', 'EWRAM -> VRAM 16-bit', 'IWRAM -> palette 16-bit', 'EWRAM fill 32-bit',
           'VRAM fill 32-bit']
cases = [f'{name} at WAITCNT {ws}' for ws in ('0000', '4317') for name in regions]
cc, qemu = armcore.toolchain()
with tempfile.TemporaryDirectory() as directory:
    out = Path(directory)
    check, cart = armcore.build(out, cc, 'cpuset.c', 'cpuset-cart.S')
    armcore.image(out, cc, 'cpuset-bios.S', 'gba_bios.bin', 0)
    cost = {}
    for jit in ('0', '1'):
        output = armcore.run(qemu, check, cart, jit, str(len(cases)), str(out)).splitlines()
        rows = [tuple(map(int, line.split())) for line in output[:len(cases)]]
        reloaded = [tuple(map(int, line.split())) for line in output[len(cases):]]
        # The state was saved after the second group's first case; the load must restore its wait states.
        # Block boundaries after the load's cache flush may move an interrupt by a call: allow one.
        assert len(reloaded) == len(regions), (jit, len(reloaded))
        for name, again, before in zip(cases[len(regions) + 1:], reloaded[1:], rows[len(regions) + 1:]):
            assert max(abs(a - b) for a, b in zip(again, before)) <= 1, (jit, name, 'calls after a state load',
                                                                        again, 'before', before)
        window = 4 * 280896
        cost[jit] = [(window / full - window / empty) / 64 for empty, full in rows]
    # Cost above the IWRAM baseline of the same kind: the part the memory regions add. The rest (the loop's
    # own instructions and branch) belongs to the general cycle model and differs between the engines.
    kind = [0, 1, 2, 0, 0, 0, 1, 0, 0, 0, 1, 1, 2, 2]
    extra = {jit: [c - cost[jit][len(regions) * (i // len(regions)) + kind[i % len(regions)]]
                   for i, c in enumerate(cost[jit])] for jit in cost}
    failed = 0
    for i, name in enumerate(cases):
        interpreter, recompiler = extra['0'][i], extra['1'][i]
        bad = abs(interpreter - recompiler) > 0.25
        failed += bad
        print(f"{'FAIL' if bad else 'ok  '} {name}: {interpreter:.2f} (interpreter) and {recompiler:.2f} (recompiler) "
              f"cycles a unit above IWRAM; totals {cost['0'][i]:.2f} and {cost['1'][i]:.2f}")
    ws0 = regions.index('cartridge WS0 -> IWRAM 32-bit')
    assert cost['0'][len(regions) + ws0] < cost['0'][ws0], 'the interpreter ignores WAITCNT'
    assert not failed, f'{failed} of {len(cases)} cases differ between the engines'
