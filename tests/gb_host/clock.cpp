#include <cassert>
#include <cstdio>
#include "mem/huc3.h"
#include "mem/rtc.h"

static std::time_t wall = 1700000000;
extern "C" std::time_t __wrap_time(std::time_t *out)
{
    if (out)
        *out = wall;
    return wall;
}

static void latch(gambatte::Rtc &rtc)
{
    rtc.latch(0);
    rtc.latch(1);
}

static void write(gambatte::Rtc &rtc, unsigned reg, unsigned value)
{
    rtc.set(true, reg);
    rtc.write(value);
}

int main()
{
    const unsigned day = 86400;
    gambatte::Rtc rtc;
    gambatte::Rtc::Persist &clock = rtc.persist();
    clock.base = wall + 3600;
    latch(rtc);
    assert(clock.base == static_cast<uint64_t>(wall));
    assert(clock.dh == 0 && clock.dl == 0 && clock.h == 0 && clock.m == 0 && clock.s == 0);
    wall += 61;
    latch(rtc);
    assert(clock.m == 1 && clock.s == 1);

    clock.base = wall + 3600;
    write(rtc, 8, 12);
    write(rtc, 9, 34);
    write(rtc, 10, 5);
    write(rtc, 11, 7);
    write(rtc, 12, 0x41);
    wall -= 7200;
    latch(rtc);
    assert(clock.dh == 0x41 && clock.dl == 7 && clock.h == 5 && clock.m == 34 && clock.s == 12);
    write(rtc, 12, 1);
    ++wall;
    latch(rtc);
    assert(clock.dh == 1 && clock.dl == 7 && clock.h == 5 && clock.m == 34 && clock.s == 13);

    clock.base = wall - 512 * day + 1;
    latch(rtc);
    assert(clock.dh == 1 && clock.dl == 255 && clock.h == 23 && clock.m == 59 && clock.s == 59);
    ++wall;
    latch(rtc);
    assert(clock.dh == 0x80 && clock.dl == 0 && clock.s == 0);

    gambatte::HuC3Chip huc;
    huc.setRamflag(0x0B);
    huc.persist().base = wall + 3600;
    huc.write(0xA000, 0x47);
    huc.write(0xA000, 0x10);
    assert(huc.persist().base == static_cast<uint64_t>(wall) && huc.persist().data == 0);
    wall += day + 180;
    huc.write(0xA000, 0x10);
    assert(huc.persist().data == 0x1003);

    wall = -1;
    huc.write(0xA000, 0x43);
    for (unsigned i = 0; i < 6; i++)
        huc.write(0xA000, 0x3F);
    assert(huc.persist().base == 0);
    write(rtc, 12, 1);
    assert(clock.base == 0);
    std::puts("MBC3 and HuC3 clocks recover from a backward clock without wrapping");
}
