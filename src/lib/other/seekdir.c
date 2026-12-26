/* MINIX lib/other/_seekdir.c: reset the directory position. No read-ahead
 * buffer exists in CP32, so the descriptor already holds the logical offset. */
#include "../posix/dirent.h"
#include "../../fs/fs.h"

IRAM_EXT int seekdir(struct cp32_dir *dir,long position)
{
  if(!dir || dir->fd<0) return -FILE_BAD_FD;
  if(position<0 || position%16) return -SUPER_INVALID;
  return fd_seek(dir->fd,position,0,0);
}
