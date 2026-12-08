/* MINIX misc.c do_fork/do_exec/do_exit, bounded for CP32's serialized service. */
#include "fproc.h"
struct cp32_fproc *cp32_fproc_suspended;
CP32_FS_TEXT static int holds_directory(const struct cp32_fproc *p,unsigned ino)
{ return p && p->pid && (p->cwd_inode==ino || p->root_inode==ino); }

/* A live process holds both its cwd and its root, including across exec. */
CP32_FS_TEXT int cp32_fproc_dir_busy(unsigned ino,const struct cp32_fproc *active,
                                    const struct cp32_fproc *other)
{
  const struct cp32_fproc *p;
  if(!ino)return 0;
  if(holds_directory(active,ino) || holds_directory(other,ino))return 1;
  for(p=cp32_fproc_suspended;p;p=p->suspended)if(holds_directory(p,ino))return 1;
  return 0;
}
/* MINIX get_filp first resolves the descriptor in the calling fproc. */
CP32_FS_TEXT int cp32_fproc_handle(const struct cp32_fproc *p,int fd)
{ return p && p->pid && (unsigned)fd<CP32_FPROC_FDS ? p->fds[fd]:0; }

CP32_FS_TEXT int cp32_fproc_close(struct cp32_fproc *p,int fd)
{
  int handle=cp32_fproc_handle(p,fd);
  if(!handle)return -CP32_FILE_BAD_FD;
  p->fds[fd]=0;p->cloexec&=~(1U<<fd);
  return handle>0 ? cp32_fd_close(handle-1):0;
}
CP32_FS_TEXT void cp32_fproc_exit(struct cp32_fproc *p)
{
  unsigned i;
  for(i=0;i<CP32_FPROC_FDS;i++) {
    if(p->fds[i]>0)cp32_fd_close(p->fds[i]-1);
    p->fds[i]=0;
  }
  p->cloexec=0;p->pid=0;
}
CP32_FS_TEXT int cp32_fproc_clone(struct cp32_fproc *child,const struct cp32_fproc *parent,unsigned pid)
{
  unsigned i;int handle,fd;
  if(child==parent || child->pid || !parent->pid || !pid)return -CP32_SUPER_INVALID;
  *child=*parent;child->suspended=0;child->lifecycle=0;
  for(i=0;i<CP32_FPROC_FDS;i++)child->fds[i]=0;
  for(i=0;i<CP32_FPROC_FDS;i++) {
    handle=parent->fds[i];
    if(handle>0) {
      fd=cp32_fd_dup(handle-1);
      if(fd<0){cp32_fproc_exit(child);return fd;}
      handle=fd+1;
    }
    child->fds[i]=handle;
  }
  child->pid=pid;return 0;
}
CP32_FS_TEXT void cp32_fproc_exec(struct cp32_fproc *p)
{
  unsigned i;
  for(i=0;i<CP32_FPROC_FDS;i++)if(p->cloexec&(1U<<i))cp32_fproc_close(p,(int)i);
  p->cloexec=0;
}
/* MINIX stadir.c:change replaces only the selected directory after full
 * validation. Existing file descriptions and the other anchor stay live. */
CP32_FS_TEXT static int change_directory(struct cp32_fproc *p,cp32_disk_reader read,
    unsigned capacity,const char *path,unsigned short *anchor)
{
  const struct cp32_fs_credentials ids={p->euid,p->egid};
  struct cp32_minix_super super;
  struct cp32_minix_stat st;
  int r;
  if(!p->pid)return -CP32_SUPER_INVALID;
  r=cp32_fs_lookup_as(read,capacity,p->root_inode,p->cwd_inode,path,&ids,&super,&st,0);
  if(r)return r;
  if((st.mode&0170000)!=0040000)return -CP32_FILE_NOT_DIR;
  if(!cp32_fs_allowed(st.mode,st.uid,st.gid,&ids,1))return -CP32_FILE_ACCESS;
  *anchor=(unsigned short)st.inode;
  return 0;
}
CP32_FS_TEXT int cp32_fproc_tty(const struct cp32_fproc *p,int fd)
{
  int handle=cp32_fproc_handle(p,fd);
  return !handle ? -9:handle>0 ? -25:0;
}
CP32_FS_TEXT int cp32_fproc_chdir(struct cp32_fproc *p,cp32_disk_reader read,unsigned capacity,const char *path)
{ return change_directory(p,read,capacity,path,&p->cwd_inode); }
CP32_FS_TEXT int cp32_fproc_chroot(struct cp32_fproc *p,cp32_disk_reader read,unsigned capacity,const char *path)
{ return p->euid ? -CP32_FILE_PERM:change_directory(p,read,capacity,path,&p->root_inode); }

/* One status word per boot terminal description. Aliases and forked clients
 * share these words just as inode descriptions share their status and offset. */
static unsigned short tty_flags[3]={CP32_O_RDONLY,CP32_O_WRONLY,CP32_O_WRONLY};
CP32_FS_TEXT int cp32_fproc_flags(struct cp32_fproc *p,int fd,int command,unsigned arg)
{
  int handle=cp32_fproc_handle(p,fd);
  if(!handle)return -CP32_FILE_BAD_FD;
  if(command==CP32_F_GETFD)return !!(p->cloexec&(1U<<fd));
  if(command==CP32_F_SETFD) {
    if(arg&~CP32_FD_CLOEXEC)return -CP32_SUPER_INVALID;
    p->cloexec=(p->cloexec&~(1U<<fd))|((arg&1)<<fd);return 0;
  }
  if(command!=CP32_F_GETFL && command!=CP32_F_SETFL)return -CP32_SUPER_INVALID;
  if(handle>0)return cp32_fd_fcntl(handle-1,command,arg);
  unsigned short *flags=&tty_flags[-handle-1];
  if(command==CP32_F_GETFL)return *flags;
  *flags=(*flags&CP32_O_ACCMODE)|(arg&(CP32_O_APPEND|CP32_O_NONBLOCK));return 0;
}

/* Validate before replacing the target. An occupied inode descriptor can be
 * reused even if all backend slots are full. */
CP32_FS_TEXT int cp32_fproc_dup2(struct cp32_fproc *p,int source,int target)
{
  int handle=cp32_fproc_handle(p,source),old,r;
  if(!handle || (unsigned)target>=CP32_FPROC_FDS)return -CP32_FILE_BAD_FD;
  if(source==target)return target;
  old=p->fds[target];
  if(handle>0) {
    r=old>0 ? cp32_fd_dup2(handle-1,old-1):cp32_fd_dup(handle-1);
    if(r<0)return r;
    handle=r+1;
  } else if(old>0)cp32_fd_close(old-1);
  p->fds[target]=handle;p->cloexec&=~(1U<<target);return target;
}
CP32_FS_TEXT int cp32_fproc_dupfd(struct cp32_fproc *p,int source,unsigned minimum)
{
  unsigned fd;
  if(!cp32_fproc_handle(p,source))return -CP32_FILE_BAD_FD;
  if(minimum>=CP32_FPROC_FDS)return -CP32_SUPER_INVALID;
  for(fd=minimum;fd<CP32_FPROC_FDS;fd++)if(!p->fds[fd])return cp32_fproc_dup2(p,source,(int)fd);
  return -CP32_FILE_LIMIT;
}
