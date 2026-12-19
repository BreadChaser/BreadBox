/* Cartridge stream imports supplied by the app. GPL-2.0-or-later. */
#ifndef BB_NES_CART_IO_H
#define BB_NES_CART_IO_H
#include <minizip/unzip.h>
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#include <mbedtls/sha256.h>
#endif
typedef struct bb_nes_cart_io {
 __typeof__(unzGetGlobalInfo64) *unzGetGlobalInfo64;
 __typeof__(unzGoToFirstFile) *unzGoToFirstFile;
 __typeof__(unzGetCurrentFileInfo64) *unzGetCurrentFileInfo64;
 __typeof__(unzGetFilePos64) *unzGetFilePos64;
 __typeof__(unzGoToNextFile) *unzGoToNextFile;
 __typeof__(unzGoToFilePos64) *unzGoToFilePos64;
 __typeof__(unzOpenCurrentFile) *unzOpenCurrentFile;
 __typeof__(unzReadCurrentFile) *unzReadCurrentFile;
 __typeof__(unzOpen64) *unzOpen64;
 __typeof__(unzCloseCurrentFile) *unzCloseCurrentFile;
 __typeof__(unzClose) *unzClose;
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 unsigned char *import_header; /* Optional verified iNES header for Save slots. */
 __typeof__(mbedtls_sha256_init) *mbedtls_sha256_init;
 __typeof__(mbedtls_sha256_starts_ret) *mbedtls_sha256_starts_ret;
 __typeof__(mbedtls_sha256_update_ret) *mbedtls_sha256_update_ret;
 __typeof__(mbedtls_sha256_finish_ret) *mbedtls_sha256_finish_ret;
 __typeof__(mbedtls_sha256_free) *mbedtls_sha256_free;
#endif
} bb_nes_cart_io;
#endif
