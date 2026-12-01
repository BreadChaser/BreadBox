"""Compare psg.cpp's sequences between the exact build and the ultrasonic shortcuts.

Per sequence and side: no packed-sum wrap (every level within the four channels' full range at NR50 = 0x77),
every 64-cycle output window within one channel unit of the exact average, and the running sum within 64
unit-cycles (one window of one unit), so the audible band is the exact one. One unit at NR50 = 0x77 is 512.
hold-wave-switch must match exactly while the wave holds its sample (the first 2003 cycles). route-wave-p2
changes NR51 every 128 cycles; a remainder is dropped at each change (never carried to the other side), so
its running sum is bounded per 128-cycle routing segment: one window plus the dropped remainder."""
import sys

UNIT = 512
FULL = 4 * 15 * UNIT


def runs(path):
    out = {}
    for line in open(path):
        name, *pairs = line.split()
        out[name] = [tuple(int(v) for v in p.split(',')) for p in pairs]
    return out


fast, exact = runs(sys.argv[1]), runs(sys.argv[2])
assert fast.keys() == exact.keys() and fast
for name in fast:
    a, b = fast[name], exact[name]
    assert len(a) == len(b), name
    for side in (0, 1):
        x = [p[side] for p in a]
        y = [p[side] for p in b]
        assert max(map(abs, y)) <= FULL, f'{name}: the exact build leaves the range'
        assert max(map(abs, x)) <= FULL, f'{name}: side {side} wraps the packed sum (level {max(map(abs, x))})'
        worst = running = worst_running = 0
        segment = 2 if name.startswith('route') else 0   # windows per routing segment
        limit = 128 if segment else 64
        for w in range(1, len(x) // 64):  # the first window holds the trigger delay
            if segment and w % segment == 0:
                running = 0
            d = sum(x[w * 64:(w + 1) * 64]) - sum(y[w * 64:(w + 1) * 64])
            worst = max(worst, abs(d) / 64 / UNIT)
            running += d
            worst_running = max(worst_running, abs(running) / UNIT)
        assert worst <= 1.0, f'{name}: side {side}: a window differs by {worst:.2f} units'
        assert worst_running <= limit, f'{name}: side {side}: the running sum drifts by {worst_running:.0f} unit-cycles'
        print(f'{name} side {side}: windows within {worst:.2f} units, running sum within {worst_running:.0f} unit-cycles')
    if name == 'hold-wave-switch':
        assert a[:2003] == b[:2003], 'hold-wave-switch: the held sample differs before the first fetch'
print('PASS: sound unit sequences: no wrap, windows within one unit, running sums within one window')
