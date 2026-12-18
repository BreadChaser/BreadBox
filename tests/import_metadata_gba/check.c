#include "gba_kind.h"
#include <assert.h>

/* Compile the pinned loader and expose its static table and guessed-EEPROM bit
 * inside this fixture. Provide the cartridge I/O and the storage normally
 * supplied to the loader by the CPU, serial and libretro modules. */
#include "../../gba-core/gba_memory.c"

enum { MIB = 1024 * 1024, MAX_ROM = 32 * MIB, CHUNK = 256 * 1024 };

struct RFILE {
    const unsigned char *data;
    size_t size, pos;
};
u8 *memory_map_read[8 * 1024];
u32 idle_loop_target_pc;
u32 translation_gate_targets;
u32 translation_gate_target_pc[MAX_TRANSLATION_GATES];
int serial_mode;

static struct RFILE image;
static unsigned char cart[MAX_ROM + 4096], scratch[CHUNK];
static unsigned cases, unknowns, overrides, fixtures;

RFILE *filestream_open(const char *path, unsigned mode, unsigned hints)
{
    (void)path;
    (void)mode;
    (void)hints;
    image.pos = 0;
    return &image;
}

int filestream_close(RFILE *file)
{
    assert(file == &image);
    return 0;
}

int64_t filestream_get_size(RFILE *file)
{
    return file->size;
}

int64_t filestream_seek(RFILE *file, int64_t offset, int origin)
{
    assert(origin == SEEK_SET && offset >= 0 && (uint64_t)offset <= file->size);
    file->pos = (size_t)offset;
    return offset;
}

int64_t filestream_read(RFILE *file, void *dest, int64_t bytes)
{
    assert(bytes >= 0 && file->pos <= file->size);
    size_t count = (size_t)bytes;
    if (count > file->size - file->pos)
        count = file->size - file->pos;
    assert(file->pos + count <= sizeof(cart));
    memcpy(dest, file->data + file->pos, count);
    file->pos += count;
    return count;
}

typedef struct {
    size_t bytes, position;
} reader;

static bool read_rom(void *arg, size_t offset, void *dest, size_t bytes)
{
    reader *rom = arg;
    assert(offset == rom->position && bytes && offset <= rom->bytes);
    if (bytes > rom->bytes - offset)
        return false;
    memcpy(dest, cart + offset, bytes);
    rom->position += bytes;
    return true;
}

static bb_gba_kind reference(unsigned cache)
{
    uint32_t rtc_data[3];
    gba_rom_budget(cache);
    assert(load_gamepak(NULL, "memory.gba", FEAT_AUTODETECT, FEAT_DISABLE, SERIAL_MODE_DISABLED) == 0);
    const bool clock = retro_get_rtc(rtc_data) != 0;
    switch (backup_type_reset) {
    case BACKUP_SRAM:
        return (bb_gba_kind){BB_GBA_KIND_SRAM, {32 * 1024, 0}, clock};
    case BACKUP_FLASH:
        assert(flash_bank_cnt == FLASH_SIZE_64KB || flash_bank_cnt == FLASH_SIZE_128KB);
        return (bb_gba_kind){BB_GBA_KIND_FLASH, {64 * 1024 * flash_bank_cnt, 0}, clock};
    case BACKUP_EEPROM:
        if (!backup_type_eeprom_guessed)
            return (bb_gba_kind){BB_GBA_KIND_EEPROM, {512, 8192}, clock};
        break;
    default:
        assert(backup_type_reset == BACKUP_UNKN);
    }
    return (bb_gba_kind){0};
}

static bool equal(bb_gba_kind a, bb_gba_kind b)
{
    return a.kind == b.kind && a.ram_bytes[0] == b.ram_bytes[0] &&
           a.ram_bytes[1] == b.ram_bytes[1] && a.has_rtc == b.has_rtc;
}

static bb_gba_kind parity(const char *name, size_t bytes, size_t scratch_size)
{
    image = (struct RFILE){cart, bytes, 0};
    const size_t mapped = bytes <= MAX_ROM ? bytes : MAX_ROM;
    reader rom = {mapped, 0};
    const bb_gba_kind actual = bb_gba_kind_detect(cart + 0xac, mapped, read_rom, &rom,
                                                  scratch, scratch_size);
    reader input = {mapped, 0};
    bb_gba_kind choice = bb_gba_kind_import(cart + 0xac, mapped, read_rom, &input,
                                            scratch, scratch_size);
    if (actual.kind) assert(equal(actual, choice) && input.position == rom.position);
    bb_gba_kind expected = reference(4);
    if (mapped > 4 * MIB) {
        /* Compare independently against each potentially allocated prefix. */
        for (unsigned blocks = 5; blocks <= (mapped + MIB - 1) / MIB; blocks++) {
            if (!equal(expected, reference(blocks))) {
                expected = (bb_gba_kind){0};
                break;
            }
        }
    }
    if (!equal(actual, expected)) {
        fprintf(stderr, "%s (%zu bytes): got kind=%d size=%zu/%zu clock=%d, expected %d %zu/%zu %d\n",
                name, bytes, actual.kind, actual.ram_bytes[0], actual.ram_bytes[1],
                actual.has_rtc, expected.kind, expected.ram_bytes[0], expected.ram_bytes[1],
                expected.has_rtc);
        abort();
    }
    cases++;
    unknowns += actual.kind == BB_GBA_KIND_UNKNOWN;
    return actual;
}

static void make_rom(size_t bytes, const char *code, const char *title)
{
    assert(bytes <= sizeof(cart) && strlen(title) <= 12);
    memset(cart, 0, bytes);
    cart[3] = 0xea;
    memcpy(cart + 0xa0, title, strlen(title));
    memcpy(cart + 0xac, code, 4);
    cart[0xb2] = 0x96;
}

static void test_overrides(void)
{
    static const char *const tags[] = {"", "SRAM_V", "FLASH1M_V", "FLASH512_V", "EEPROM_V"};
    for (size_t i = 0; i < sizeof(gbaover) / sizeof(gbaover[0]); i++) {
        const char *code = gbaover[i].gamepak_code;
        for (size_t tag = 0; tag < sizeof(tags) / sizeof(tags[0]); tag++) {
            make_rom(4096, code, !memcmp(code, "BPE", 3) ? "POKEMON EMER" : "");
            memcpy(cart + 512, tags[tag], strlen(tags[tag]));
            parity(code, 4096, BB_GBA_KIND_MIN_SCRATCH);
        }
        overrides++;
    }
}

static void test_signatures(void)
{
    static const char *const tags[] = {"EEPROM_V", "SRAM_V", "FLASH1M_V", "FLASH512_V", "FLASH_V"};
    for (size_t i = 0; i < sizeof(tags) / sizeof(tags[0]); i++) {
        const size_t len = strlen(tags[i]);
        const size_t positions[] = {0, 2345, 4096 - len, 189, CHUNK - 3};
        for (size_t p = 0; p < sizeof(positions) / sizeof(positions[0]); p++) {
            const size_t bytes = p == 4 ? 2 * CHUNK : 4096;
            make_rom(bytes, "A7OE", "");
            memcpy(cart + positions[p], tags[i], len);
            parity(tags[i], bytes, p == 4 ? CHUNK : BB_GBA_KIND_MIN_SCRATCH);
        }
        for (size_t j = 0; j < sizeof(tags) / sizeof(tags[0]); j++) {
            make_rom(4096, "A7OE", "");
            memcpy(cart + 512, tags[i], len);
            memcpy(cart + 1024, tags[j], strlen(tags[j]));
            parity("conflicting primary tags", 4096, CHUNK);
        }
    }
}

static void test_cache(void)
{
    make_rom(2 * MIB, "A7OE", "");
    memcpy(cart + MIB, "SRAM_V", 6);
    parity("two-block fallback", 2 * MIB, CHUNK);
    memcpy(cart + MIB + CHUNK - 4, "FLASH1M_V", 9);
    parity("fallback crossing reader boundary with SRAM precedence", 2 * MIB, CHUNK);
    memset(cart + MIB, 0, 6);
    parity("fallback crossing reader boundary", 2 * MIB, CHUNK);
    memset(cart + MIB + CHUNK - 4, 0, 9);
    memcpy(cart + MIB + 1, "SRAM_V", 6);
    parity("unaligned fallback tag", 2 * MIB, CHUNK);

    make_rom(3 * MIB, "A7OE", "");
    memcpy(cart + 2 * MIB - 4, "FLASH512_V", 10);
    parity("fallback crossing a core block", 3 * MIB, CHUNK);
    memcpy(cart + 3 * MIB - 8, "SRAM_V", 6);
    parity("fallback with a start in final ten bytes", 3 * MIB, CHUNK);
    memcpy(cart + 2 * MIB + 128, "EEPROM_V", 8);
    parity("fallback-only EEPROM", 3 * MIB, CHUNK);
    memset(cart + 2 * MIB + 128, 0, 8);
    memcpy(cart + 2 * MIB + 144, "FLASH_V", 7);
    parity("trimmed middle block", 2 * MIB + 151, 197);
    parity("trimmed incomplete tag", 2 * MIB + 150, 197);

    make_rom(6 * MIB, "A7OE", "");
    memcpy(cart + 4 * MIB, "SRAM_V", 6);
    parity("fallback absent from minimum cache", 6 * MIB, CHUNK);
    memcpy(cart + 2 * MIB, "FLASH_V", 7);
    parity("fallback disagrees by cache size", 6 * MIB, CHUNK);
    memset(cart + 4 * MIB, 0, 6);
    memcpy(cart + 4 * MIB, "FLASH512_V", 10);
    parity("fallback agrees across cache sizes", 6 * MIB, CHUNK);
    memcpy(cart + 640, "SRAM_V", 6);
    memcpy(cart + MIB, "EEPROM_V", 8);
    parity("primary skips the fallback", 6 * MIB, CHUNK);

    make_rom(MAX_ROM + 4096, "A7OE", "");
    memcpy(cart + 2 * MIB, "FLASH512_V", 10);
    memcpy(cart + MAX_ROM, "EEPROM_V", 8);
    parity("overdump beyond the mapped range", MAX_ROM + 4096, CHUNK);
    memcpy(cart + MAX_ROM - 16, "SRAM_V", 6);
    parity("fallback disagrees only at the largest cache", MAX_ROM, CHUNK);
    make_rom(MIB - 123, "A7OE", "");
    memcpy(cart + MIB - 131, "EEPROM_V", 8);
    parity("trimmed mirrored MiB", MIB - 123, CHUNK);
}

static void test_header(void)
{
    make_rom(192, "U33X", "");
    memcpy(cart + 64, "EEPROM_V", 8);
    parity("solar clock with EEPROM", 192, CHUNK);
    make_rom(32768, "????", "POKEMON RUBY");
    parity("title-only Pokemon with sanitized code", 32768, CHUNK);
    make_rom(32768, "Home", "");
    memcpy(cart + 512, "FLASH1M_V", 9);
    parity("known mixed-case code and Flash128", 32768, CHUNK);
    make_rom(32768, "ZZZZ", "");
    memcpy(cart + 512, "FLASH1M_V", 9);
    parity("unknown code forces clock on Flash128", 32768, CHUNK);
    make_rom(32768, "BPRE", "POKEMON FIRE");
    memcpy(cart + 512, "SRAM_V", 6);
    parity("known Pokemon with an SRAM tag", 32768, CHUNK);
    cart[0xb2] = 0;
    parity("nonstandard header overrides the SRAM tag", 32768, CHUNK);
    cart[0xb2] = 0x96;
    memcpy(cart + 0xa0, "NEW FIRE RED", 12);
    parity("altered title overrides the SRAM tag", 32768, CHUNK);
    make_rom(16 * MIB + 1, "BPRE", "POKEMON FIRE");
    memcpy(cart + 512, "SRAM_V", 6);
    parity("expanded cartridge overrides the SRAM tag", 16 * MIB + 1, CHUNK);

    reader truncated = {191, 0};
    assert(bb_gba_kind_detect(cart + 0xac, 192, read_rom, &truncated, scratch, CHUNK).kind ==
           BB_GBA_KIND_UNKNOWN);
    reader valid = {192, 0};
    assert(bb_gba_kind_detect((const unsigned char *)"MISS", 192, read_rom, &valid,
                             scratch, CHUNK).kind == BB_GBA_KIND_UNKNOWN);

    make_rom(192, "A7OE", "");
    memcpy(cart + 64, "SRAM_V", 6);
    memcpy(scratch, cart + 0xac, 4);
    reader aliased = {192, 0};
    assert(bb_gba_kind_detect(scratch, 192, read_rom, &aliased, scratch, CHUNK).kind ==
           BB_GBA_KIND_SRAM);
}

static bb_gba_kind imported(size_t available)
{
    reader r = {available, 0};
    bb_gba_kind k = bb_gba_kind_import(cart + 0xac, 8 * MIB, read_rom, &r, scratch, CHUNK);
    if (available == 8 * MIB) assert(r.position == available);
    return k;
}

static void test_import(void)
{
    make_rom(8 * MIB, "A7KE", "");
    assert(imported(8 * MIB).kind == BB_GBA_KIND_UNKNOWN);
    memcpy(cart + 0x72e9f8, "FLASH1M_V", 9);
    assert(imported(8 * MIB).kind == BB_GBA_KIND_UNKNOWN);
    memcpy(cart + 0x72e9f8, "SRAM_V112", 9);
    assert(imported(8 * MIB).kind == BB_GBA_KIND_SRAM);
    assert(imported(8 * MIB - 1).kind == BB_GBA_KIND_UNKNOWN);
    memcpy(cart + CHUNK - 3, "SRAM_F_V", 8);
    assert(imported(8 * MIB).kind == BB_GBA_KIND_SRAM);
    memset(cart + 0x72e9f8, 0, 9);
    assert(imported(8 * MIB).kind == BB_GBA_KIND_SRAM);
    memcpy(cart + MIB - 2, "FLASH512_V", 10);
    assert(imported(8 * MIB).kind == BB_GBA_KIND_UNKNOWN);
    memset(cart + CHUNK - 3, 0, 8);
    memcpy(cart + 8 * MIB - 7, "FLASH_V", 7);
    bb_gba_kind k = imported(8 * MIB);
    assert(k.kind == BB_GBA_KIND_FLASH && k.ram_bytes[0] == 65536);
    make_rom(8 * MIB, "U33X", "");
    memcpy(cart + 5 * MIB + 3, "EEPROM_V", 8);
    k = imported(8 * MIB);
    assert(k.kind == BB_GBA_KIND_EEPROM && k.has_rtc && k.ram_bytes[0] == 512 &&
           k.ram_bytes[1] == 8192);
    memcpy(cart + 512, "SRAM_V", 6);
    assert(imported(MIB).kind == BB_GBA_KIND_SRAM);
}

static void test_fixture(const char *path)
{
    FILE *file = fopen(path, "rb");
    assert(file && !fseek(file, 0, SEEK_END));
    const long length = ftell(file);
    assert(length >= 192 && !fseek(file, 0, SEEK_SET));
    const size_t prefix = (size_t)length <= MAX_ROM ? (size_t)length : MAX_ROM;
    assert(fread(cart, 1, prefix, file) == prefix && !fclose(file));
    parity(path, (size_t)length, CHUNK);
    fixtures++;
}

int main(int argc, char **argv)
{
    assert(argc > 2);
    test_overrides();
    test_signatures();
    test_cache();
    test_header();
    test_import();
    for (int i = 1; i < argc; i++)
        test_fixture(argv[i]);
    memory_term();
    printf("import_metadata_gba: %u parity cases, %u UNKNOWN, %u table entries, %u repo fixtures\n",
           cases, unknowns, overrides, fixtures);
    return 0;
}
