/* PlayStation BIOS identification and Automatic's original filename order. */
#include "bb_bios.h"
#include "../../systems/ps1/ps1_bios_signature.h"
#ifdef BB_RESIDENT_MODULE_BUILD
#include "resident_module.h"
#ifdef __arm__
#include "mod_libc.h"
#else
#include <string.h>
#include <strings.h>
#endif
extern const bb_resident_imports *mod_imports(void);
#define BIOS_FORMAT mod_imports()->format
#define BIOS_FN(name) mod_##name
#else
#include <stdio.h>
#include <string.h>
#include <strings.h>
#define BIOS_FORMAT snprintf
#define BIOS_FN(name) name
#endif
#include "bb_bios_name.h"

/* Public checksums of retail PlayStation BIOS images (the libretro database lists the same), with the SCPH model
 * number of each. */
static const uint32_t known_crc[] = {0x3B601FC8u, 0x37157331u, 0x9BB87C4Bu, 0x3539DEF6u, 0xBC190209u, 0x8C93A399u,
                                     0xFF3EEB8Cu, 0x8D8CB7E4u, 0xD786F0B9u, 0x502224B6u, 0x318178BFu};
static const uint16_t known_model[] = {1000, 1001, 1002, 3000, 3500, 5000, 5500, 5501, 5502, 7001, 7502};
/* The names the core tried first, in its order (core/frontend/libretro.c loadPSXBios); every other file follows. */
static const char first_names[] = "scph5500.bin\0scph5501.bin\0scph5502.bin\0psxonpsp660.bin\0"
                                  "scph101.bin\0scph7001.bin\0scph1001.bin\0";

static bool read_version(const uint8_t *data, size_t length, char version[8])
{
	static const char mark[] = "System ROM Version ";
	for (size_t i = 0; i + sizeof(mark) <= length; i++) {
		if (memcmp(data + i, mark, sizeof(mark) - 1)) continue;
		size_t at = i + sizeof(mark) - 1, n = 0;
		while (at < length && n < 7 && (data[at] == '.' || (data[at] >= '0' && data[at] <= '9')))
			version[n++] = (char)data[at++];
		version[n] = 0;
		if (n) return true;
	}
	return false;
}

bool BIOS_FN(bb_bios_classify_ps1)(const uint8_t *head, size_t head_len, const uint8_t *tail, size_t tail_len, uint32_t crc,
                          bb_bios_entry *out)
{
	if (head_len < BB_BIOS_HEAD || tail_len < BB_BIOS_TAIL) return false;
	if (PSX_BIOS_BAD_HEADER(head)) return false;
	out->crc = crc;
	const uint8_t *region = tail + tail_len - (PSX_BIOS_BYTES - PSX_BIOS_REGION_OFFSET);
	out->region = PSX_BIOS_IS_EU(region) ? BB_BIOS_REGION_EU
	            : PSX_BIOS_IS_JP(region, crc) ? BB_BIOS_REGION_JP : BB_BIOS_REGION_US;
	char model[BB_BIOS_NAME_LEN] = "PlayStation BIOS";
	bool retail = false;
	for (unsigned i = 0; i < sizeof(known_crc) / sizeof(known_crc[0]); i++)
		if (known_crc[i] == crc) {
			BIOS_FORMAT(model, sizeof(model), "SCPH-%u", known_model[i]);
			retail = true;
		}
	char version[8] = "";
	if (!read_version(tail, tail_len, version)) read_version(head, head_len, version);
	char detail[24];
	BIOS_FORMAT(detail, sizeof(detail), "(%s%s%s)",
	         out->region == BB_BIOS_REGION_EU ? "Europe" : out->region == BB_BIOS_REGION_JP ? "Japan" : "USA",
	         version[0] ? ", " : "", version);
	/* A modified or fan-translated BIOS has no retail checksum: name it by its file, so two of them can be told apart. */
	const char *slash = strrchr(out->file, '/'), *file = slash ? slash + 1 : out->file;
	if (!retail && file[0]) bb_bios_fit_name(file, strlen(detail) + 1, model);
	/* the model or fitted file name and the details always fit the name (retail: 9 + 1 + 18; a file leaves room) */
	const size_t m = strlen(model), d = strlen(detail);
	memcpy(out->name, model, m);
	out->name[m] = ' ';
	memcpy(out->name + m + 1, detail, d + 1);
	return true;
}

unsigned BIOS_FN(bb_ps1_bios_image_size)(const char *name, uint32_t size)
{
	if (size != PSX_BIOS_BYTES || !strcmp(name, "HLE")) return 0;
	for (; *name; name++)
		if (!strncasecmp(name, "unirom", 6)) return 0;
	return PSX_BIOS_BYTES;
}
int BIOS_FN(bb_ps1_bios_preference)(const char *name)
{
	int i = 0;
	for (const char *first = first_names; *first; first += strlen(first) + 1, i++)
		if (!strcasecmp(name, first)) return i;
	return 100;
}
