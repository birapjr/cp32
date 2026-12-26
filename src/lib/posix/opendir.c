/* MINIX lib/posix/_opendir.c: own a directory fd, validate with fstat,
 * set NONBLOCK/CLOEXEC. CP32 uses caller-owned storage instead of malloc. */
#include "dirent.h"
#include "../../fs/fs.h"

IRAM_EXT int opendir(cp32_disk_reader read,unsigned capacity,
                               const char *path,struct cp32_dir *dir)
{
  struct minix_stat info;
  int fd,result,flags;
  if(!dir || dir->fd!=-1) return -SUPER_INVALID;
  fd=fd_open(read,capacity,path);
  if(fd<0) return fd;
  result=fd_fstat(fd,&info);
  if(!result && (info.mode & 0170000)!=0040000) result=-FILE_NOT_DIR;
  if(!result) {
    flags=fd_fcntl(fd,F_GETFD,0);
    result=flags<0 ? flags : fd_fcntl(fd,F_SETFD,flags|FD_CLOEXEC);
  }
  if(!result) {
    flags=fd_fcntl(fd,F_GETFL,0);
    result=flags<0 ? flags : fd_fcntl(fd,F_SETFL,flags|O_NONBLOCK);
  }
  if(result) { fd_close(fd); return result; }
  dir->fd=fd;
  return 0;
}
