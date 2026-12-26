#ifndef LIB_DIRENT_H
#define LIB_DIRENT_H
#include "../../fs/type.h"
/* Caller-owned, unbuffered MINIX V2 directory stream. Initialize before
 * opening; do not copy an open stream or manipulate its owned descriptor.
 * This is a kernel-linked library interface, not the POSIX DIR/errno ABI. */
struct cp32_dir { int fd; };
#define DIR_INIT { -1 }
struct cp32_dirent { unsigned inode; char name[15]; };
IRAM_EXT int opendir(cp32_disk_reader read,unsigned capacity,
                               const char *path,struct cp32_dir *dir);
/* 1=entry, 0=EOF, negative error. Output is unchanged on EOF/error. */
IRAM_EXT int readdir(struct cp32_dir *dir,struct cp32_dirent *entry);
IRAM_EXT int closedir(struct cp32_dir *dir);
IRAM_EXT int rewinddir(struct cp32_dir *dir);
IRAM_EXT long telldir(struct cp32_dir *dir);
/* Byte positions from telldir; aligned positions beyond EOF are permitted. */
IRAM_EXT int seekdir(struct cp32_dir *dir,long position);
#endif
