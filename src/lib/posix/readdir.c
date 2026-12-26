/* MINIX _readdir: return one live entry, skipping deleted slots. The FS
 * decoder retains endian, inode allocation and console-name validation. */
#include "dirent.h"
#include "../../fs/fs.h"

IRAM_EXT int readdir(struct dir *dir,struct dirent *entry)
{
  struct dirent next = {0,{0}};
  int result;
  if(!dir || dir->fd<0) return -FILE_BAD_FD;
  if(!entry) return -SUPER_INVALID;
  result=fd_readdir(dir->fd,&next.inode,next.name);
  if(result==1) *entry=next;
  return result;
}
