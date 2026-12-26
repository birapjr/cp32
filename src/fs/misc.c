/* MINIX misc.c:do_dup responsibilities, on the bounded single-client table. */
#include "fs.h"

FS_TEXT int fd_dup(int fd)
{
  /* MINIX libc dup is implemented using fcntl(F_DUPFD, 0). */
  return fd_fcntl(fd,F_DUPFD,0);
}

FS_TEXT int fd_dup2(int fd,int target)
{
  if(target<0 || target>=OPEN_MAX) return -FILE_BAD_FD;
  return fd_share(fd,target);
}
