/* MINIX misc.c do_fork/do_exec/do_exit, bounded for CP32's serialized service. */
#include "fproc.h"
struct cp32_fproc *cp32_fproc_suspended;
FS_TEXT void fproc_exit(struct cp32_fproc *p)
{
  unsigned i;
  for(i=0;i<FPROC_FDS;i++) {
    if(p->fds[i])fd_close(p->fds[i]-1);
    p->fds[i]=0;
  }
  if(p->input)fd_close(p->input-1);
  p->input=0;p->cloexec=0;p->pid=0;
}
FS_TEXT int fproc_clone(struct cp32_fproc *child,const struct cp32_fproc *parent,unsigned pid)
{
  unsigned i;int fd;
  if(child==parent || child->pid || !parent->pid || !pid)return -SUPER_INVALID;
  *child=*parent;child->suspended=0;child->lifecycle=0;
  for(i=0;i<FPROC_FDS;i++)child->fds[i]=0;
  child->input=0;
  for(i=0;i<FPROC_FDS;i++)if(parent->fds[i]) {
    fd=fd_dup(parent->fds[i]-1);
    if(fd<0)goto failed;
    child->fds[i]=fd+1;
  }
  if(parent->input) {
    fd=fd_dup(parent->input-1);if(fd<0)goto failed;
    child->input=fd+1;
  }
  child->pid=pid;return 0;
failed:
  fproc_exit(child);return fd;
}
FS_TEXT void fproc_exec(struct cp32_fproc *p)
{
  unsigned i;
  for(i=0;i<FPROC_FDS;i++)if((p->cloexec&(1U<<i)) && p->fds[i]) {
    fd_close(p->fds[i]-1);p->fds[i]=0;
  }
  p->cloexec=0;
}
FS_TEXT int fproc_chdir(struct cp32_fproc *p,cp32_disk_reader read,unsigned capacity,const char *path)
{
  if(!p->pid || p->root_inode!=1)return -SUPER_INVALID;
  if(!path || !*path)return -FILE_NOT_FOUND;
  return minix_chdir(read,capacity,p->cwd,path);
}
/* Descriptor flags are local; open-description flags are shared by dup/clone. */
FS_TEXT int fproc_flags(struct cp32_fproc *p,int fd,int command,unsigned arg)
{
  unsigned slot;
  if(!p->pid || fd<3 || fd>=3+FPROC_FDS || !p->fds[fd-3])return -FILE_BAD_FD;
  slot=fd-3;
  if(command==F_GETFD)return !!(p->cloexec&(1U<<slot));
  if(command==F_SETFD) {
    if(arg&~FD_CLOEXEC)return -SUPER_INVALID;
    p->cloexec=(p->cloexec&~(1U<<slot))|((arg&1)<<slot);return 0;
  }
  if(command!=F_GETFL && command!=F_SETFL)return -SUPER_INVALID;
  return fd_fcntl(p->fds[slot]-1,command,arg);
}

/* MINIX do_dup: validate both local descriptors before closing any target.
 * Backend dup2 can reuse the occupied target even when all slots are full. */
FS_TEXT int fproc_dup2(struct cp32_fproc *p,int source,int target)
{
  int r;
  if(!p->pid || source<3 || source>=3+FPROC_FDS ||
     target<3 || target>=3+FPROC_FDS || !p->fds[source-3])return -FILE_BAD_FD;
  if(source==target)return target;
  r=p->fds[target-3] ? fd_dup2(p->fds[source-3]-1,p->fds[target-3]-1):
                      fd_dup(p->fds[source-3]-1);
  if(r<0)return r;
  p->fds[target-3]=r+1;p->cloexec&=~(1U<<(target-3));return target;
}

/* F_DUPFD searches the caller's namespace, never the backend's numbering. */
FS_TEXT int fproc_dupfd(struct cp32_fproc *p,int source,unsigned minimum)
{
  unsigned slot;int r;
  if(!p->pid || source<3 || source>=3+FPROC_FDS || !p->fds[source-3])return -FILE_BAD_FD;
  if(minimum>=3+FPROC_FDS)return -SUPER_INVALID;
  if(minimum<3)minimum=3; /* reserved callback-backed standard streams */
  for(slot=minimum-3;slot<FPROC_FDS;slot++)if(!p->fds[slot])break;
  if(slot==FPROC_FDS)return -FILE_LIMIT;
  r=fd_dup(p->fds[source-3]-1);if(r<0)return r;
  p->fds[slot]=r+1;p->cloexec&=~(1U<<slot);return slot+3;
}
