// Host-only FS substitute for the DSP firmware dump test.
#ifndef HOST_DSP_3DS_H
#define HOST_DSP_3DS_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef unsigned char u8;
typedef unsigned short u16;
typedef short s16;
typedef unsigned int u32;
typedef unsigned long long u64;
typedef int Handle;
typedef unsigned long Result;
typedef int FS_ArchiveID;
typedef struct { u32 type; u32 size; const void *data; } FS_Path;
enum { MEDIATYPE_NAND = 1, FS_OPEN_READ = 1, PATH_BINARY = 1 };
#define R_FAILED(r) ((long)(r) < 0)
#define R_SUCCEEDED(r) ((long)(r) >= 0)
Result FSUSER_OpenFileDirectly(Handle *out, FS_ArchiveID id, FS_Path archive_path,
	FS_Path file_path, u32 flags, u32 attributes);
Result FSFILE_GetSize(Handle h, u64 *size);
Result FSFILE_Read(Handle h, u32 *bytes, u64 offset, void *buf, u32 len);
Result FSFILE_Close(Handle h);
#endif
