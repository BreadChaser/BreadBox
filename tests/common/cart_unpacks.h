/* Count real complete inflations, excluding directory and header probes. */
#include <minizip/unzip.h>
#include <sys/stat.h>
#include <utime.h>
static unsigned full_reads;
static ZPOS64_T remaining;
int __real_unzOpenCurrentFile(unzFile);
int __real_unzReadCurrentFile(unzFile,void *,unsigned);
int __wrap_unzOpenCurrentFile(unzFile z)
{
 unz_file_info64 info;
 assert(unzGetCurrentFileInfo64(z,&info,NULL,0,NULL,0,NULL,0)==UNZ_OK);
 remaining=info.uncompressed_size;
 return __real_unzOpenCurrentFile(z);
}
int __wrap_unzReadCurrentFile(unzFile z,void *out,unsigned want)
{
 int got=__real_unzReadCurrentFile(z,out,want);
 if(got>0 && !(remaining-=(unsigned)got))full_reads++;
 return got;
}
static void replace_same_stamp(const char *path)
{
 struct stat before,after;
 assert(!stat(path,&before));
 assert(!rename("Replacement [Rev 2].zip",path));
 struct utimbuf stamp={before.st_atime,before.st_mtime};
 assert(!utime(path,&stamp) && !stat(path,&after));
 assert(before.st_size==after.st_size && before.st_mtime==after.st_mtime);
}
