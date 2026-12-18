"""Compare channels 1-4 with their ultrasonic shortcuts against the exact per-step output.

Wave periods of 1 and 2 repeat the 32-step wave every 32 or 64 cycles, and noise clocked every 4 or 8
cycles is averaged over aligned 32-cycle blocks with the remainder carried, so the sum over each 64-cycle
output window matches the exact sum up to rounding. Audible periods must not take a shortcut: their raw
deltas are compared byte for byte. Squares at period 8 or less (32.8 kHz and up) play their duty-weighted
average, rounded to a whole unit."""
import re
import sys


def runs(path):
    result = {}
    for line in open(path):
        name, *values = line.split()
        result[name] = [int(v) for v in values]
    return result


def levels(deltas):
    level, out = 0, []
    for d in deltas:
        level = (level + d) & 0xFFFFFFFF
        out.append(level - (1 << 32) if level & 0x80000000 else level)
    return out


fast, exact = runs(sys.argv[1]), runs(sys.argv[2])
assert fast.keys() == exact.keys()
for name in fast:
    if int(re.search(r'period(\d+)', name)[1]) > (8 if 'noise' in name or 'square' in name else 2):
        assert fast[name] == exact[name], f'{name}: an audible period changed'
        continue
    a, b = levels(fast[name]), levels(exact[name])
    windows = len(a) // 64
    # The first window holds the trigger delay: the exact path keeps the old sample until the first fetch,
    # the fast path does the same, but the first window's block boundaries differ.
    skip = {0}
    worst = running = worst_running = 0
    for w in range(windows):
        sa, sb = sum(a[w * 64:(w + 1) * 64]), sum(b[w * 64:(w + 1) * 64])
        if w:
            running += sa - sb
            worst_running = max(worst_running, abs(running))
        if w not in skip:
            worst = max(worst, abs(sa - sb) / 64)
    limit = 64
    assert worst <= 1.0, f'{name}: a 64-cycle window differs by {worst} units'
    assert worst_running <= limit, f'{name}: the running sum drifts by {worst_running} unit-cycles'
    factor = 1.5
    changes = sum(1 for d in fast[name] if d), sum(1 for d in exact[name] if d)
    assert changes[0] * factor < changes[1], f'{name}: shortcut not taken'
    print(f'{name}: windows within {worst:.2f} units, running sum within {worst_running} unit-cycles, '
          f'{changes[0]} changes instead of {changes[1]}')
print('PASS: ultrasonic square, wave and noise keep their averages; audible periods unchanged')
