"""A state load (postcard, rewind) restores WAITCNT, so the memory timing must follow it: the real ARM
core under qemu, both engines, times a BIOS CpuSet from the cartridge after a load that crosses a
WAITCNT change (state-timing-cart.S, state-timing.c). The count after the load must equal the
uninterrupted run's; on the interpreter the cartridge's wait states must also show (0x4317 cheaper
than 0x0000), so the test cannot pass by ignoring WAITCNT."""
import tempfile
from pathlib import Path
import armcore

cc, qemu = armcore.toolchain()
with tempfile.TemporaryDirectory() as directory:
    check, cart = armcore.build(Path(directory), cc, 'state-timing.c', 'state-timing-cart.S')
    for jit in ('0', '1'):
        engine, uninterrupted, after_load, at_0000, waitcnt = armcore.run(qemu, check, cart, jit).split()
        print(f'{engine}: CpuSet {uninterrupted} cycles uninterrupted, {after_load} after a state load '
              f'(WAITCNT {waitcnt}), {at_0000} at WAITCNT 0000')
        assert waitcnt == '4317', waitcnt
        assert after_load == uninterrupted, (engine, uninterrupted, after_load)
        if jit == '0':
            assert int(uninterrupted) < int(at_0000), (uninterrupted, at_0000)
