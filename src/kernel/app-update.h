#ifndef APP_UPDATE_H
#define APP_UPDATE_H
#include "../fs/fs.h"
struct cp32_update_entry {const char *path;const unsigned char *bytes;unsigned size;};
/* Synchronous install; caller reports each entry and stops at the first error. */
IRAM_EXT int update_one(cp32_disk_reader,cp32_disk_writer,unsigned,
                               const struct cp32_update_entry *);
/* Create missing /readme only; existing regular files are preserved. */
IRAM_EXT int update_readme(cp32_disk_reader,cp32_disk_writer,unsigned);
#endif
