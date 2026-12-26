#ifndef LIB_DIRENT_H
#define LIB_DIRENT_H
#include "../../fs/type.h"
/* Caller-owned, unbuffered MINIX V2 directory stream. Initialize before
 * opening; do not copy an open stream or manipulate its owned descriptor.
 * This is a kernel-linked library interface, not the POSIX DIR/errno ABI. */
struct dir { int fd; };
#define DIR_INIT { -1 }
struct dirent { unsigned inode; char name[15]; };
IRAM_EXT int opendir(disk_reader read,unsigned capacity,
                               const char *path,struct dir *dir);
/* 1=entry, 0=EOF, negative error. Output is unchanged on EOF/error. */
IRAM_EXT int readdir(struct dir *dir,struct dirent *entry);
IRAM_EXT int closedir(struct dir *dir);
IRAM_EXT int rewinddir(struct dir *dir);
IRAM_EXT long telldir(struct dir *dir);
/* Byte positions from telldir; aligned positions beyond EOF are permitted. */
IRAM_EXT int seekdir(struct dir *dir,long position);
#endif
