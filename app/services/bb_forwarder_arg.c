#include <string.h>

#include "bb_forwarder_arg.h"
#include "bb_forwarder_internal.h"

#if defined(__3DS__) && !defined(BB_FORWARDER_STUB)
#include "cold_code.h"
BB_MENU_OBJECT_TEXT_CONST;
#endif

bool bb_forwarder_utf8_next(const uint8_t **text, uint32_t *scalar)
{
	const uint8_t *p = *text;
	uint32_t value = *p++;
	if (value >= 0x80) {
		if (value < 0xc2 || value > 0xf4)
			return false;
		unsigned count = value < 0xe0 ? 1 : value < 0xf0 ? 2 : 3;
		uint32_t min = count == 1 ? 0x80 : count == 2 ? 0x800 : 0x10000;
		value &= 0x7f >> (count + 1);
		for (unsigned i = 0; i < count; ++i) {
			if ((*p & 0xc0) != 0x80)
				return false;
			value = value << 6 | (*p++ & 0x3f);
		}
		if (value < min || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff))
			return false;
	}
	*text = p;
	*scalar = value;
	return true;
}

static bool zeroed(const uint8_t *p, size_t size)
{
	for (size_t i = 0; i < size; ++i)
		if (p[i])
			return false;
	return true;
}

static bool path_segments(const uint8_t *path, const uint8_t *end)
{
	for (const uint8_t *start = path; start < end;) {
		const uint8_t *slash = memchr(start, '/', (size_t)(end - start));
		const uint8_t *stop = slash ? slash : end;
		size_t len = (size_t)(stop - start);
		if (!len || (len == 1 && start[0] == '.') ||
		    (len == 2 && !memcmp(start, "..", 2)) ||
		    memchr(start, ':', len) || memchr(start, '\\', len) ||
		    (slash && slash + 1 == end))
			return false;
		start = slash ? slash + 1 : end;
	}
	return true;
}

bool bb_forwarder_arg_valid(const uint8_t *arg, size_t size)
{
	if (!arg || size != BB_FORWARDER_ARG_SIZE || memcmp(arg, "BBFW\1\0\0\0", 8))
		return false;

	const uint8_t *system = arg + BB_FORWARDER_SYSTEM_OFFSET;
	size_t len = 0;
	while (len < BB_FORWARDER_SYSTEM_SIZE && system[len]) {
		uint8_t c = system[len++];
		if (!(c >= 'a' && c <= 'z') && !(c >= '0' && c <= '9'))
			return false;
	}
	if (!len || len == BB_FORWARDER_SYSTEM_SIZE ||
	    !zeroed(system + len, BB_FORWARDER_SYSTEM_SIZE - len) ||
	    zeroed(arg + BB_FORWARDER_ID_OFFSET, BB_FORWARDER_ID_SIZE))
		return false;

	const uint8_t *path = arg + BB_FORWARDER_PATH_OFFSET;
	const uint8_t *end = memchr(path, 0, BB_FORWARDER_PATH_SIZE);
	if (!end || !zeroed(end, (size_t)(arg + size - end)))
		return false;
	if (path != end && (end - path <= 6 || memcmp(path, "sdmc:/", 6) ||
			    !path_segments(path + 6, end)))
		return false;
	while (path < end) {
		uint32_t scalar;
		if (!bb_forwarder_utf8_next(&path, &scalar) || scalar < 0x20 || scalar == 0x7f)
			return false;
	}
	return true;
}
