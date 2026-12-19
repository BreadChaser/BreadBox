#include "app_paths.h"

static unsigned storage_logs_prepared;

static int *mock_storage_error(void)
{
 static int error;
 return &error;
}

static int mock_storage_mkdir(const char *path, mode_t mode)
{
 assert(strcmp(path, BBP_LOGS_DIR) == 0 && mode == 0777);
 storage_logs_prepared++;
 return 0;
}

static int mock_storage_stat(const char *path, struct stat *out)
{
 assert(strcmp(path, BBP_STORAGE_STAMP_DIR) == 0);
 *out = (struct stat){.st_mode = S_IFDIR};
 return 0;
}

/* The app folder lists the folders a start needs except the logs: that one is made, once, and nothing else is. */
static unsigned storage_listed;
static DIR *mock_storage_open_dir(const char *path)
{
 assert(strcmp(path, BBP_ROOT) == 0);
 return (DIR *)&storage_listed;
}

static struct dirent *mock_storage_read_dir(DIR *dir)
{
 static const char *const names[] = {"bios", "saves", "states", "Cache"};
 static struct dirent entry;
 assert((unsigned *)dir == &storage_listed);
 if (storage_listed >= sizeof names / sizeof *names) return NULL;
 snprintf(entry.d_name, sizeof entry.d_name, "%s", names[storage_listed++]);
 return &entry;
}

static int mock_storage_close_dir(DIR *dir)
{
 assert((unsigned *)dir == &storage_listed);
 return 0;
}

static void test_part_storage_boot(const bb_resident_exports *exp)
{
 const bb_storage_io io = {.error = mock_storage_error, .make_dir = mock_storage_mkdir, .stat_file = mock_storage_stat,
  .open_dir = mock_storage_open_dir, .read_dir = mock_storage_read_dir, .close_dir = mock_storage_close_dir};
 exp->storage_prepare(&io, NULL, 0);
 assert(storage_logs_prepared == 1);
}
