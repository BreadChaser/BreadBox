/* Read the cartridge once and let gpSP consume the verified resident bytes.
 * This adapter also hands over the open file for the core's on-demand pages. */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#include "gba_cart_vfs.h"
#include "libretro.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef __3DS__
#include "cold_code.h"
#else
#define BB_MENU_CODE
#endif

typedef struct retro_vfs_file_handle file_handle;
extern file_handle *gpsp_retro_vfs_file_open_impl(const char *, unsigned, unsigned);
extern int gpsp_retro_vfs_file_close_impl(file_handle *);
extern int64_t gpsp_retro_vfs_file_size_impl(file_handle *);
extern int64_t gpsp_retro_vfs_file_seek_impl(file_handle *, int64_t, int);
extern int64_t gpsp_retro_vfs_file_read_impl(file_handle *, void *, uint64_t);
extern unsigned gpsp_gamepak_buffer_count;

static FILE *rom;
static struct {
    const char *path;
    unsigned char **buffers;
    uint32_t size, resident, block, position, required;
    void (*resident_done)(void);
    bool handed_off;
} loading;

static file_handle *rom_handle(void) { return (file_handle *)&rom; }

BB_MENU_CODE bool gba_cart_vfs_prepare_warm(const char *path, uint32_t verified_bytes)
{
    if (rom) return false;
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    struct stat st;
    if (fstat(fileno(file), &st) || st.st_size < 192 || gba_cart_mapped_bytes(st.st_size) != verified_bytes) {
        fclose(file);
        return false;
    }
    /* A zero block size selects direct reads for a ROM with a verified hit.
     * Keep offsets on the descriptor. The FILE only owns its lifetime. */
    rom = file;
    loading.path = path;
    loading.size = verified_bytes;
    return true;
}

void gba_cart_vfs_finish(void)
{
    if (rom && loading.path) {
        if (loading.handed_off) fseek(rom, loading.position, SEEK_SET);
        else { fclose(rom); rom = NULL; }
    }
    memset(&loading, 0, sizeof(loading));
}

static bool report_progress(bool (*progress)(unsigned, unsigned), unsigned *next, unsigned at, unsigned size)
{
    if (!progress || (at < *next && at < size)) return true;
    *next = at + size / 8;
    return progress(at, size);
}

static bool read_cartridge(FILE *file, unsigned char **buffers, unsigned count, unsigned block,
                           gba_cart_id *cart, bool (*progress)(unsigned, unsigned))
{
    struct stat st;
    if (fstat(fileno(file), &st) || st.st_size < 192) return false;
    off_t length = st.st_size;
    uint32_t bytes = gba_cart_mapped_bytes(length);
    gba_cart_hash *hash = gba_cart_hash_start(bytes);
    unsigned offset = 0, next = 0;
    bool ok = hash && report_progress(progress, &next, 0, bytes);
    for (unsigned i = 0; ok && i < count && offset < bytes; i++) {
        uint32_t n = bytes - offset < block ? bytes - offset : block;
        unsigned char *buf = buffers[i];
        ok = buf && fread(buf, 1, n, file) == n && gba_cart_hash_add(hash, buf, n);
        offset += n;
        if (ok) ok = report_progress(progress, &next, offset, bytes);
    }
    loading.resident = offset;
    unsigned chunk = 1024 * 1024;
    void *tail = NULL;
    if (ok && offset < bytes) {
        if (chunk > bytes - offset) chunk = bytes - offset;
        tail = malloc(chunk);
        if (!tail && chunk > 256 * 1024) {
            chunk = 256 * 1024;
            tail = malloc(chunk);
        }
    }
    while (ok && offset < bytes) {
        unsigned n = bytes - offset < chunk ? bytes - offset : chunk;
        ok = tail && fread(tail, 1, n, file) == n && gba_cart_hash_add(hash, tail, n);
        offset += n;
        if (ok) ok = report_progress(progress, &next, offset, bytes);
    }
    free(tail);
    ok = ok && (length > GBA_CART_MAX_BYTES || fgetc(file) == EOF) && !ferror(file);
    if (!gba_cart_hash_finish(hash, ok ? cart : NULL)) return false;
    return !gba_cart_needs_banks(length, cart->header);
}

bool gba_cart_vfs_prepare(const char *path, unsigned char **buffers, unsigned count, unsigned block,
                          gba_cart_id *cart, void (*resident_done)(void),
                          bool (*progress)(unsigned, unsigned))
{
    if (!block || rom) return false;
    FILE *file = fopen(path, "rb");
    if (!file) return false;
    if (!read_cartridge(file, buffers, count, block, cart, progress)) {
        fclose(file);
        return false;
    }
    rom = file;
    loading.path = path;
    loading.buffers = buffers;
    loading.size = cart->size;
    loading.block = block;
    loading.resident_done = resident_done;
    return true;
}

static file_handle *cart_open(const char *path, unsigned mode, unsigned hints)
{
    if (!loading.path || strcmp(path, loading.path)) return gpsp_retro_vfs_file_open_impl(path, mode, hints);
    if (loading.handed_off || mode != RETRO_VFS_FILE_ACCESS_READ) return NULL;
    loading.handed_off = true;
    return rom_handle();
}

static int cart_close(file_handle *file)
{
    if (file != rom_handle()) return gpsp_retro_vfs_file_close_impl(file);
    int rc = fclose(rom);
    rom = NULL;
    return rc;
}

static int64_t cart_seek(file_handle *file, int64_t offset, int position)
{
    if (file != rom_handle()) return gpsp_retro_vfs_file_seek_impl(file, offset, position);
    if (!loading.path) return fseek(rom, offset, position) ? -1 : ftell(rom);
    int64_t at = position == RETRO_VFS_SEEK_POSITION_START ? 0 :
        position == RETRO_VFS_SEEK_POSITION_CURRENT ? (int64_t)loading.position :
        position == RETRO_VFS_SEEK_POSITION_END ? (int64_t)loading.size : -1;
    if (at < 0 || offset < -at || offset > (int64_t)GBA_CART_MAX_BYTES - at) return -1;
    at += offset;
    if (!loading.block && at != loading.position && lseek(fileno(rom), at, SEEK_SET) != at) return -1;
    loading.position = (uint32_t)at;
    return at;
}

static BB_MENU_CODE uint32_t read_warm(int fd, unsigned char *out, uint32_t bytes)
{
    uint32_t done = 0;
    while (done < bytes) {
        ssize_t got = read(fd, out + done, bytes - done);
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0) break;
        done += (uint32_t)got;
    }
    return done;
}

static int64_t cart_read(file_handle *file, void *data, uint64_t count)
{
    if (file != rom_handle()) return gpsp_retro_vfs_file_read_impl(file, data, count);
    /* gpSP opens the file to size its cache. On the first read the actual
     * allocated count is available, including partial allocation. */
    if (loading.path && !loading.required && count) {
        unsigned block = loading.block ? loading.block : 1024u * 1024u;
        unsigned cache_bytes = gpsp_gamepak_buffer_count * block;
        if (!loading.block && loading.size > cache_bytes)
            gba_cart_vfs_finish(); /* Keep this open stream for buffered paging. */
        else
            loading.required = cache_bytes < loading.size ? cache_bytes : loading.size;
    }
    if (!loading.path) return fread(data, 1, count, rom);
    unsigned char *out = data;
    uint32_t start = loading.position;
    if (start >= loading.size) return 0;
    uint32_t remaining = loading.size - start;
    if (count < remaining) remaining = (uint32_t)count;
    if (!loading.block) {
        uint32_t done = read_warm(fileno(rom), out, remaining);
        loading.position += done;
        return done;
    }
    while (remaining && loading.position < loading.resident) {
        unsigned block = loading.position / loading.block, within = loading.position % loading.block;
        unsigned size = loading.block - within;
        if (size > remaining) size = remaining;
        memcpy(out, loading.buffers[block] + within, size);
        loading.position += size;
        remaining -= size;
        out += size;
    }
    if (remaining && !fseek(rom, loading.position, SEEK_SET))
        loading.position += fread(out, 1, remaining, rom);
    unsigned returned = loading.position - start;
    if (loading.resident_done && loading.required && loading.position == loading.required)
        loading.resident_done();
    return returned;
}

static int64_t cart_tell(file_handle *file)
{
    /* gpSP reads the BIOS sequentially and queries position only for a ROM. */
    if (file != rom_handle()) return -1;
    return loading.path ? (int64_t)loading.position : ftell(rom);
}

static int64_t cart_size(file_handle *file)
{
    if (file != rom_handle()) return gpsp_retro_vfs_file_size_impl(file);
    if (loading.path) return loading.size;
    long old = ftell(rom);
    if (old < 0 || fseek(rom, 0, SEEK_END)) return -1;
    long size = ftell(rom);
    return fseek(rom, old, SEEK_SET) ? -1 : size;
}

void gba_cart_vfs_interface(struct retro_vfs_interface_info *info)
{
    static struct retro_vfs_interface vfs = {
        .open = cart_open, .close = cart_close, .read = cart_read, .seek = cart_seek,
        .tell = cart_tell, .size = cart_size
    };
    *info = (struct retro_vfs_interface_info){.required_interface_version = 2, .iface = &vfs};
}
