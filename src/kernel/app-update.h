#ifndef APP_UPDATE_H
#define APP_UPDATE_H
#include "../fs/fs.h"
struct update_entry {const char *path;const unsigned char *bytes;unsigned size;};
/* Synchronous install; caller reports each entry and stops at the first error. */
IRAM_EXT int update_one(disk_reader,disk_writer,unsigned,
                               const struct update_entry *);
/* Create missing /readme only; existing regular files are preserved. */
IRAM_EXT int update_readme(disk_reader,disk_writer,unsigned);
#endif
