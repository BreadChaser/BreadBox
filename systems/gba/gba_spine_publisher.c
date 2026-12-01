#include "gba_spine_publisher.h"
#include "gba_cart.h"
#include "cold_code.h"
#include <stddef.h>

static const struct { char code[2], name[11]; } publishers[] BB_MENU_TEXT_CONST = {
	{ {'0', '1'}, "Nintendo" }, { {'0', '8'}, "Capcom" }, { {'4', '1'}, "Ubisoft" }, { {'4', 'Q'}, "Disney" },
	{ {'5', '2'}, "Activision" }, { {'5', 'G'}, "Majesco" }, { {'6', '9'}, "EA" }, { {'7', '8'}, "THQ" },
	{ {'8', 'P'}, "SEGA" }, { {'A', '4'}, "Konami" }, { {'A', 'F'}, "Namco" }, { {'B', '2'}, "Bandai" },
};

BB_MENU_CODE uint8_t gba_spine_publisher_id(const char *path)
{
	unsigned char header[192];
	if (!gba_cart_catalog_header(path, header)) return 0;
	for (unsigned i = 0; i < sizeof(publishers) / sizeof(publishers[0]); i++)
		if (header[0xb0] == publishers[i].code[0] && header[0xb1] == publishers[i].code[1])
			return i + 1;
	return 0;
}

BB_MENU_CODE const char *gba_spine_publisher_name(uint8_t id)
{
	return id && id <= sizeof(publishers) / sizeof(publishers[0]) ? publishers[id - 1].name : NULL;
}
