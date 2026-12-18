#include "import_metadata_gb.h"

bb_sc_status bb_sc_gb_import_metadata(uint8_t cartridge_type, uint8_t ram_size_code,
                                     bb_sc_gb_metadata *metadata)
{
    /* cartridge.cpp:983-1038 selects mapper and RAM banks.
     * cartridge_libretro.cpp:13-44 lists battery and RTC cartridge types. */
    bb_sc_gb_metadata cart = {.options.target = BB_SC_GB, .has_battery = true};
    if (!metadata) return BB_SC_ARGUMENT;
    switch (cartridge_type) {
    case 0x03: /* MBC1 */
    case 0x09: /* ROM + RAM */
    case 0x1b: case 0x1e: /* MBC5, with optional rumble */
    case 0xff: /* HuC1 */
        break;
    case 0x06:
        cart.options.target = BB_SC_GB_MBC2;
        break;
    case 0x0f: case 0x10:
        cart.has_rtc = true;
        /* fall through */
    case 0x13:
        cart.options.target = BB_SC_GB_MBC3;
        break;
    case 0xfe: /* HuC3 uses its own clock layout. The GB target imports its RAM. */
        cart.has_rtc = true;
        break;
    case 0x00: case 0x01: case 0x02: case 0x05: case 0x08:
    case 0x11: case 0x12:
    case 0x19: case 0x1a: case 0x1c: case 0x1d:
    case 0xea: /* Unlicensed MBC1 variant recognized by the core. */
        return BB_SC_NO_BATTERY;
    default:
        return BB_SC_UNSUPPORTED;
    }

    /* Physical widths from the header. Gambatte exposes whole banks in
     * cartridge_libretro.cpp:60-66, so conversion pads 2 KiB and 64 KiB. */
    static const size_t ram_bytes[] = {0, 2048, 8192, 32768, 131072, 65536};
    if (ram_size_code >= sizeof(ram_bytes) / sizeof(ram_bytes[0])) return BB_SC_HEADER;
    cart.options.ram_bytes = ram_bytes[ram_size_code];
    if (cart.options.target == BB_SC_GB_MBC2)
        cart.options.ram_bytes = 512; /* Internal nibble RAM regardless of the header. */
    else if (!ram_size_code && cartridge_type == 0x09)
        cart.options.ram_bytes = 8192; /* Gambatte supplies a bank for plain RAM carts. */
    else if (!ram_size_code && !(cart.options.target == BB_SC_GB_MBC3 && cart.has_rtc))
        return BB_SC_WRONG_CHIP;
    *metadata = cart;
    return BB_SC_OK;
}
