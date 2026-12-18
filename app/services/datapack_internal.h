#ifndef DATAPACK_INTERNAL_H
#define DATAPACK_INTERNAL_H

#include "bb_datapack.h"

#include "datapack_manifest.h"

#define DP_PATH_MAX 160

enum dp_kind dp_section_kind(const dp_section *s);
bool dp_parse(const char *json, size_t n, dp_manifest *out);
bool dp_read(const char *path, dp_manifest *out);

enum dp_result { DP_OK, DP_DAMAGE, DP_IO, DP_STOP };
bool dp_clear(const char *path, bool (*stop)(void));
enum dp_result dp_verify(const char *path, const char *copy, const dp_section *s, bool (*stop)(void));
enum dp_result dp_unpack(const char *archive, const char *dir, unsigned version, bool (*stop)(void));
bool dp_manifest_move(const char *from, const char *dir);
#endif
