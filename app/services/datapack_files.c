#include "datapack_internal.h"
#include "bb_paths.h"
#include "cold_code.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <mbedtls/sha256.h>
#ifdef __3DS__
#include <reent.h>
int _rmdir_r(struct _reent *r, const char *path);
#define rmdir(path) _rmdir_r(_REENT, path)
BB_MENU_OBJECT_TEXT_CONST;
#endif

#define SETTINGS_FILES_MAX 256
#define SETTINGS_FILE_MAX (512 * 255)
#define BUFFER_SIZE 4096

/* Pack folders have one subdirectory, made by the settings unpacker. */
static bool clear_folder(const char *dir, bool top, bool (*stop)(void))
{
	if (stop && stop()) return false;
	DIR *d = opendir(dir);
	if (!d) return errno == ENOENT;
	struct dirent *de;
	bool ok = true;
	while ((!stop || !stop()) && (de = readdir(d))) {
		if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
		char path[DP_PATH_MAX];
		int n = snprintf(path, sizeof(path), "%s/%s", dir, de->d_name);
		if (n < 0 || (size_t)n >= sizeof(path)) { ok = false; break; }
		if (top && !strcmp(de->d_name, "settings")) ok = clear_folder(path, false, stop);
		else ok = unlink(path) == 0;
		if (!ok) break;
	}
	closedir(d);
	return ok && (!stop || !stop()) && !rmdir(dir);
}

bool dp_clear(const char *path, bool (*stop)(void)) { return clear_folder(path, true, stop); }

bool dp_manifest_move(const char *from, const char *dir)
{
	char path[DP_PATH_MAX];
	snprintf(path, sizeof(path), "%s/manifest.json", dir);
	return !rename(from, path);
}

enum dp_result dp_verify(const char *path, const char *copy, const dp_section *s, bool (*stop)(void))
{
	FILE *in = fopen(path, "rb");
	if (!in) return DP_IO;
	FILE *out = copy ? fopen(copy, "wb") : NULL;
	unsigned char *buf = malloc(BUFFER_SIZE), digest[32];
	mbedtls_sha256_context hash;
	mbedtls_sha256_init(&hash);
	enum dp_result result = buf && (!copy || out) && !mbedtls_sha256_starts_ret(&hash, 0) ? DP_OK : DP_IO;
	size_t total = 0;
	while (result == DP_OK) {
		if (stop && stop()) { result = DP_STOP; break; }
		size_t n = fread(buf, 1, BUFFER_SIZE, in);
		if (!n) break;
		total += n;
		if (total > s->size) { result = DP_DAMAGE; break; }
		if (mbedtls_sha256_update_ret(&hash, buf, n) || (out && fwrite(buf, 1, n, out) != n)) result = DP_IO;
	}
	if (ferror(in)) result = DP_IO;
	fclose(in);
	if (out && fclose(out)) result = DP_IO;
	if (result == DP_OK) {
		if (mbedtls_sha256_finish_ret(&hash, digest)) result = DP_IO;
		else if (total != s->size) result = DP_DAMAGE;
		else {
			static const char hex[] = "0123456789abcdef";
			for (unsigned i = 0; i < sizeof(digest); i++)
				if (s->sha[2 * i] != hex[digest[i] >> 4] || s->sha[2 * i + 1] != hex[digest[i] & 15]) {
					result = DP_DAMAGE;
					break;
				}
		}
	}
	mbedtls_sha256_free(&hash);
	free(buf);
	if (copy && result != DP_OK) unlink(copy);
	return result;
}

static bool pack_line(FILE *f, char *line, size_t cap)
{
	size_t len = 0;
	int c;
	while ((c = fgetc(f)) != EOF && c != '\n') {
		if (len == cap - 1 || c < 32 || c > 126) return false;
		line[len++] = c;
	}
	line[len] = 0;
	return c == '\n';
}

static bool ini_name(const char *s)
{
	size_t len = strlen(s);
	if (len < 5 || len > 63 || strcmp(s + len - 4, ".ini") || !strcmp(s, "defaults.ini")) return false;
	for (size_t i = 0; i < len - 4; i++)
		if (!((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= '0' && s[i] <= '9') || s[i] == '-')) return false;
	return true;
}

static enum dp_result unpack_file(FILE *in, const char *path, char *buf, size_t size, bool (*stop)(void))
{
	FILE *out = fopen(path, "wb");
	if (!out) return DP_IO;
	enum dp_result result = DP_OK;
	while (size && result == DP_OK) {
		if (stop && stop()) { result = DP_STOP; break; }
		size_t n = size < BUFFER_SIZE ? size : BUFFER_SIZE;
		if (fread(buf, 1, n, in) != n) result = ferror(in) ? DP_IO : DP_DAMAGE;
		else if (fwrite(buf, 1, n, out) != n) result = DP_IO;
		size -= n;
	}
	if (fclose(out)) result = DP_IO;
	return result;
}

static enum dp_result unpack(FILE *in, const char *dir, unsigned version, char *buf, bool (*stop)(void), unsigned *count)
{
	char line[96], path[DP_PATH_MAX];
	bool have_version = false;
	if (!pack_line(in, line, sizeof(line)) || strcmp(line, "PSX3D-PRESETS 1")) return DP_DAMAGE;
	for (unsigned i = 0;; i++) {
		if (stop && stop()) return DP_STOP;
		if (!pack_line(in, line, sizeof(line))) return DP_DAMAGE;
		if (!strcmp(line, "END")) break;
		char *space = strchr(line, ' ');
		if (!space || i == SETTINGS_FILES_MAX) return DP_DAMAGE;
		*space++ = 0;
		bool is_version = !strcmp(line, "VERSION");
		if ((!is_version && !ini_name(line)) || (is_version && have_version)) return DP_DAMAGE;
		if (!*space || strspn(space, "0123456789") != strlen(space)) return DP_DAMAGE;
		unsigned long size = strtoul(space, NULL, 10);
		if (!size || size > SETTINGS_FILE_MAX) return DP_DAMAGE;
		if (is_version) {
			char want[16];
			int n = snprintf(want, sizeof(want), "%u\n", version);
			if (size != (unsigned)n || fread(buf, 1, size, in) != size || memcmp(buf, want, size)) return DP_DAMAGE;
			snprintf(path, sizeof(path), "%s/VERSION", dir);
			FILE *out = fopen(path, "wb");
			if (!out) return DP_IO;
			bool ok = fwrite(buf, 1, size, out) == size;
			if (fclose(out) || !ok) return DP_IO;
			have_version = true;
		} else {
			snprintf(path, sizeof(path), "%s/%.63s", dir, line);
			struct stat st;
			if (!stat(path, &st)) return DP_DAMAGE;
			if (errno != ENOENT) return DP_IO;
			enum dp_result result = unpack_file(in, path, buf, size, stop);
			if (result != DP_OK) return result;
			(*count)++;
		}
	}
	return have_version && *count && fgetc(in) == EOF ? DP_OK : DP_DAMAGE;
}

enum dp_result dp_unpack(const char *archive, const char *dir, unsigned version, bool (*stop)(void))
{
	FILE *in = fopen(archive, "rb");
	if (!in) return DP_IO;
	char *buf = malloc(BUFFER_SIZE);
	unsigned count = 0;
	enum dp_result result = buf && !mkdir(dir, 0777) ? unpack(in, dir, version, buf, stop, &count) : DP_IO;
	if (ferror(in)) result = DP_IO;
	fclose(in);
	free(buf);
	if (result == DP_OK) {
		char path[DP_PATH_MAX];
		snprintf(path, sizeof(path), "%s/COUNT", dir);
		FILE *out = fopen(path, "w");
		if (!out) return DP_IO;
		bool ok = fprintf(out, "%u\n", count) > 0;
		if (fclose(out) || !ok) return DP_IO;
	}
	return result;
}

#ifdef BB_DATAPACK_FIXTURE
/* An emulator fixture can serve a pack from its own card. Shipping builds have only HTTPS. */
int datapack_fixture_fetch(const char *url, const char *path, size_t limit, long *http, bool (*stop)(void))
{
#define FIXTURE_DIR BBP_DATA_FIXTURE_DIR "/"
	if (strncmp(url, APP_DATA_URL, sizeof(APP_DATA_URL) - 1)) return DP_FETCH_FAIL;
	FILE *marker = fopen(FIXTURE_DIR "manifest.json", "rb");
	if (!marker) return -1;
	fclose(marker);
	char src[DP_PATH_MAX];
	snprintf(src, sizeof(src), FIXTURE_DIR "%s", url + sizeof(APP_DATA_URL) - 1);
	FILE *in = fopen(src, "rb");
	*http = in ? 200 : 404;
	if (!in) return DP_FETCH_OK;
	char *buf = malloc(BUFFER_SIZE);
	FILE *out = buf ? fopen(path, "wb") : NULL;
	int result = out ? DP_FETCH_OK : DP_FETCH_FAIL;
	while (result == DP_FETCH_OK) {
		if (stop && stop()) { result = DP_FETCH_ABORT; break; }
		size_t n = fread(buf, 1, BUFFER_SIZE, in);
		if (!n) break;
		if (n > limit) result = DP_FETCH_LIMIT;
		else if (fwrite(buf, 1, n, out) != n) result = DP_FETCH_FAIL;
		else limit -= n;
	}
	if (ferror(in)) result = DP_FETCH_FAIL;
	if (out && fclose(out)) result = DP_FETCH_FAIL;
	fclose(in);
	free(buf);
	return result;
#undef FIXTURE_DIR
}
#endif
