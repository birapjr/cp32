#include "dirent.h"
#include "../../fs/fs.h"

IRAM_EXT int closedir(struct cp32_dir *dir)
{
  int result;
  if(!dir || dir->fd<0) return -FILE_BAD_FD;
  result=fd_close(dir->fd);
  if(!result) dir->fd=-1;
  return result;
}
