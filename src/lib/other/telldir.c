#include "../posix/dirent.h"
#include "../../fs/fs.h"

IRAM_EXT long telldir(struct cp32_dir *dir)
{
  unsigned position;
  int result;
  if(!dir || dir->fd<0) return -FILE_BAD_FD;
  result=fd_seek(dir->fd,0,1,&position);
  return result ? result : (long)position;
}
