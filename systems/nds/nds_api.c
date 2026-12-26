/* The app's side of the loadable Nintendo DS image: every engine function the app calls is a jump through the table the
 * image handed out (nds_core_api.h). The jumps are written once from nds_api.def, so the app's calls keep their names
 * and their C types (the headers still declare them); nothing here knows an argument. GPL-2.0-or-later. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "cold_code.h"
#include "core_blob.h"
#include "nds_blob.h"
#include "nds_core_api.h"

/* The jumps and the table check go to the layout's gaps: a Nintendo DS build keeps the shipping layout. */
BB_MENU_OBJECT;

const void *const *bb_nds_core_fns;   /* NULL until the image is loaded and its table accepted */

/* One jump per name; the assembler counts the slots (the first line of the list is slot 0). */
#define NDS_API(name) \
	".global " #name "\n.type " #name ", %function\n" #name ":\n" \
	"	ldr r12, =bb_nds_core_fns\n	ldr r12, [r12]\n	ldr r12, [r12, #(4 * nds_slot)]\n	bx r12\n	.ltorg\n" \
	"	.set nds_slot, nds_slot + 1\n"
__asm__(".text\n.arm\n.balign 4\n.set nds_slot, 0\n"
#include "nds_api.def"


);
#undef NDS_API

/* The slots of the libretro entry table (tools/build/retro-bindings.py ENTRIES) that name the table. */
enum { ENTRY_GET_MEMORY_DATA = 16, ENTRY_GET_MEMORY_SIZE = 17 };

bool bb_nds_api_attach(const bb_core_blob_header *h)
{
	bb_nds_core_fns = NULL;
	void *(*data)(unsigned) = (void *(*)(unsigned))(uintptr_t)h->entry[ENTRY_GET_MEMORY_DATA];
	size_t (*bytes)(unsigned) = (size_t (*)(unsigned))(uintptr_t)h->entry[ENTRY_GET_MEMORY_SIZE];
	const void *const *table = data(BB_NDS_API_ID);
	if (!table || bytes(BB_NDS_API_ID) != BB_NDS_API_COUNT * sizeof(void *))
		return false;
	for (unsigned i = 0; i < BB_NDS_API_COUNT; i++)
		if (!bb_core_blob_code((uint32_t)(uintptr_t)table[i], h->text_start, h->text_end))
			return false;
	bb_nds_core_fns = table;
	return true;
}

void bb_nds_api_detach(void) { bb_nds_core_fns = NULL; }
