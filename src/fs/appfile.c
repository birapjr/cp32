/* Application FS requests use an explicitly selected process record.
 * Pointer spans are validated at the kernel IPC boundary before dispatch. */
#include "fproc.h"
#include "../apps/hello/abi.h"
#include <string.h>
FS_TEXT int fs_errno(int r)
{
  switch(-r) {
    case FILE_BUSY:return -16;
    case FILE_NOT_EMPTY:return -39;
    case FILE_NOT_FOUND:return -2;
    case FILE_IS_DIR:return -21;
    case FILE_NOT_DIR:return -20;
    case FILE_NAME:return -36;
    case FILE_BAD_FD:return -9;
    case FILE_LIMIT:return -24;
    case FILE_EXISTS:return -17;
    case FILE_NOSPACE:return -28;
    case FILE_ACCESS:return -13;
    case FILE_BIG:return -27;
    case FILE_LINK_LIMIT:return -31;
    case FILE_READONLY:return -30;
    case SUPER_INVALID:return -22;
    case SUPER_UNSUPPORTED:return -38;
    default:return -5;
  }
}

/* MINIX remove_dir protects every live cwd. CP32's foreground owner supplies
 * the suspended shell record as well as the active application record. */
FS_TEXT int fproc_rmdir(struct cp32_fproc *p,const struct cp32_fproc *guard,
    cp32_disk_reader read,cp32_disk_writer write,unsigned capacity,const char *name)
{
#if ROOT_RAM
  (void)p;(void)guard;(void)read;(void)write;(void)capacity;(void)name;
  return -30;
#else
  char path[256];struct minix_stat target,cwd;int r;
  struct cp32_fproc *saved;
  if(!p->pid)return -9;
  if(!*name)return -2;
  /* Reject literal terminal dot components before abspath normalizes them. */
  {unsigned i=0,start,end;while(name[i])i++;
   end=i;while(end && name[end-1]=='/')end--;
   start=end;while(start && name[start-1]!='/')start--;
   if((end-start==1 && name[start]=='.') ||
      (end-start==2 && name[start]=='.' && name[start+1]=='.'))return -22;}
  r=minix_abspath(p->cwd,name,path);if(r)return fs_errno(r);
  r=minix_stat(read,capacity,path,&target);if(r)return fs_errno(r);
  if((target.mode&0170000)!=0040000)return -20;
  if(target.inode==1)return -16;
  if(guard && guard->pid) {
    r=minix_stat(read,capacity,guard->cwd,&cwd);if(r)return fs_errno(r);
    if(target.inode==cwd.inode)return -16;
  }
  for(saved=cp32_fproc_suspended;saved;saved=saved->suspended) {
    r=minix_stat(read,capacity,saved->cwd,&cwd);if(r)return fs_errno(r);
    if(target.inode==cwd.inode)return -16;
  }
  r=minix_rmdir(read,write,capacity,path,p->cwd);
  return r ? fs_errno(r):0;
#endif
}

FS_TEXT int fproc_file(struct cp32_fproc *p,cp32_disk_reader read,cp32_disk_writer write,unsigned capacity,unsigned op,int fd,void *buffer,unsigned arg)
{
  int r,slot;
  int *cp32_app_fds=p->fds;
  unsigned position;
  if(!p->pid)return -9;
  if(op==APP_SYNC)return 0; /* device completion is brokered by FS */
  if(op==APP_PIPE) {
    struct cp32_app_pipe_request *q=buffer;int raw[2],i,slot[2];
    if(!q)return -14;
    for(i=0;i<FPROC_FDS;i++)if(!cp32_app_fds[i])break;
    if(i==FPROC_FDS)return -24;slot[0]=i;
    for(i++;i<FPROC_FDS;i++)if(!cp32_app_fds[i])break;
    if(i==FPROC_FDS)return -24;slot[1]=i;
    r=fd_make_pipe(&raw[0],&raw[1]);if(r)return fs_errno(r);
    cp32_app_fds[slot[0]]=raw[0]+1;cp32_app_fds[slot[1]]=raw[1]+1;
    p->cloexec&=~((1U<<slot[0])|(1U<<slot[1]));
    q->fds[0]=slot[0]+3;q->fds[1]=slot[1]+3;return 0;
  }
  if(op==APP_FSINFO) {
    struct cp32_minix_space info;
    typedef char layout[(sizeof(info)==sizeof(struct cp32_app_fsinfo)) ? 1:-1];
    (void)sizeof(layout);
    r=minix_space_read(read,capacity,&info);
    if(!r)memcpy(buffer,&info,sizeof(info));
    return r ? fs_errno(r):0;
  }
  if(op==APP_DUPFD) {
    r=fproc_dupfd(p,fd,arg);return r<0 ? fs_errno(r):r;
  }
  if(op==APP_DUP2) {
    if(arg<3 || arg>=3+APP_FILE_MAX)return -9;
    r=fproc_dup2(p,fd,(int)arg);return r<0 ? fs_errno(r):r;
  }
  if(op==APP_RENAME) {
    struct cp32_app_link_request *q=buffer;
    int r=fproc_move(p,0,0,read,write,capacity,q->source,q->destination);
    return r ? fs_errno(r):0;
  }
  if(op==APP_RMDIR)return fproc_rmdir(p,0,read,write,capacity,buffer);
  if(op==APP_LINK || op==APP_RENAME_NOREPLACE) {
#if ROOT_RAM
    return -30;
#else
    struct cp32_app_link_request *q=buffer;char source[256],destination[256];
    if(!q->source[0] || !q->destination[0])return -2;
    r=minix_abspath(p->cwd,q->source,source);
    if(!r)r=minix_abspath(p->cwd,q->destination,destination);
    if(!r)r=op==APP_LINK ? minix_link(read,write,capacity,source,destination):
      minix_rename(read,write,capacity,source,destination);
    return r ? fs_errno(r):0;
#endif
  }
  if(op==APP_MKDIR || op==APP_CHMOD) {
#if ROOT_RAM
    return -30;
#else
    struct cp32_app_open_request *q=buffer;char path[256];
    if(q->flags)return -22;
    if(!q->path[0])return -2;
    r=minix_abspath(p->cwd,q->path,path);
    if(!r)r=op==APP_CHMOD ? minix_chmod(read,write,capacity,path,q->mode):
      minix_mkdir_mode(read,write,capacity,path,q->mode&~p->mask);
    return r ? fs_errno(r):0;
#endif
  }
  if(op==APP_UNLINK) {
#if ROOT_RAM
    return -30;
#else
    char path[256];
    if(!*(char *)buffer)return -2;
    r=minix_abspath(p->cwd,buffer,path);
    if(!r)r=minix_unlink(read,write,capacity,path);
    return r ? fs_errno(r):0;
#endif
  }
  if(op==APP_CHDIR) {
    r=fproc_chdir(p,read,capacity,buffer);
    return r ? fs_errno(r):0;
  }
  if(op==APP_GETCWD) {
    unsigned n=0;while(p->cwd[n])n++;n++;
    if(arg<n)return -34;
    memcpy(buffer,p->cwd,n);return 0;
  }
  if(op==APP_UMASK) {
    unsigned old=p->mask;p->mask=arg&0777;return old;
  }
  if(op>=APP_GETFD && op<=APP_SETFL) {
    r=fproc_flags(p,fd,F_GETFD+op-APP_GETFD,arg);
    return r<0 ? fs_errno(r):r;
  }
  if(op==APP_STAT) {
    char path[MINIX_PATH_MAX+1];
    struct minix_stat info;
    if(!*(char *)buffer)return -2;
    r=minix_abspath(p->cwd,buffer,path);
    if(!r)r=minix_stat(read,capacity,path,&info);
    if(!r)memcpy((char *)buffer+256,&info,sizeof(info));
    return r ? fs_errno(r) : 0;
  }
  if(op==APP_OPEN_MODE) {
    struct cp32_app_open_request *request=buffer;
    char path[MINIX_PATH_MAX+1];
    if(!request->path[0])return -2;
    for(slot=0;slot<APP_FILE_MAX;slot++)if(!cp32_app_fds[slot])break;
    if(slot==APP_FILE_MAX)return -24;
    r=minix_abspath(p->cwd,request->path,path);
    if(r)return fs_errno(r);
    r=fd_open_mode(read,write,capacity,path,request->flags,request->mode&~p->mask);
    if(r<0)return fs_errno(r);
    cp32_app_fds[slot]=r+1;p->cloexec&=~(1U<<slot);return slot+3;
  }
  if(op==APP_OPEN || op==APP_OPENDIR) {
    char path[MINIX_PATH_MAX+1];
    struct minix_stat info;
    if(!*(char *)buffer)return -2;
    for(slot=0;slot<APP_FILE_MAX;slot++)if(!cp32_app_fds[slot])break;
    if(slot==APP_FILE_MAX)return -24;
    r=minix_abspath(p->cwd,buffer,path);
    if(r)return fs_errno(r);
    r=op==APP_OPENDIR ? fd_open(read,capacity,path) :
                           fd_open_mode(read,write,capacity,path,O_RDONLY,0);
    if(r<0)return fs_errno(r);
    fd=r;r=fd_fstat(fd,&info);
    if(!r && op==APP_OPENDIR && (info.mode & 0170000)!=0040000) {
      fd_close(fd);return -20;
    }
    if(!r && op==APP_OPEN && (info.mode&0170000)!=0100000) {
      fd_close(fd);return -21;
    }
    if(r || !(info.mode & 0444)) {
      fd_close(fd);return r ? fs_errno(r) : -13;
    }
    cp32_app_fds[slot]=fd+1;return slot+3;
  }
  if(fd<3 || fd>=3+APP_FILE_MAX || !cp32_app_fds[fd-3])return -9;
  slot=fd-3;fd=cp32_app_fds[slot]-1;
  if(op==APP_FSYNC)return fd_file(fd) ? 0:-9;
  if(op==APP_DUP) {
    for(slot=0;slot<APP_FILE_MAX;slot++)if(!cp32_app_fds[slot])break;
    if(slot==APP_FILE_MAX)return -24;
    r=fd_dup(fd);if(r<0)return fs_errno(r);
    cp32_app_fds[slot]=r+1;p->cloexec&=~(1U<<slot);return slot+3;
  }
  if(op==APP_PREAD || op==APP_PWRITE) {
    struct cp32_app_position_request *q=buffer;char data[64];
    if(q->count>64 || q->offset>0x7fffffffU || q->count>0x7fffffffU-q->offset)return -22;
    if(op==APP_PWRITE) {
      if(q->count)memcpy(data,q->data,q->count);
      r=fd_pwrite(fd,data,q->count,q->offset);
    } else {
      r=fd_pread(fd,data,q->count,q->offset);
      if(r>0)memcpy(q->data,data,r);
    }
  } else if(op==APP_FCHMOD) {
#if ROOT_RAM
    r=-FILE_READONLY;
#else
    const struct cp32_minix_file *f=fd_file(fd);
    r=f ? fs_chmod_inode(f->read,write,&f->super,f->inode,arg):-FILE_BAD_FD;
#endif
  } else if(op==APP_FTRUNCATE) {
    if(arg>0x7fffffffU)return -22;
    r=fd_truncate(fd,arg);
  } else if(op==APP_WRITE) {
    char data[64];if(arg>64)return -22;
    if(arg)memcpy(data,buffer,arg);
    r=fd_write(fd,data,arg);
  } else if(op==APP_FSTAT) {
    struct minix_stat info;
    r=fd_fstat(fd,&info);
    if(!r)memcpy(buffer,&info,sizeof(info));
  } else if(op==APP_READDIR) {
    struct cp32_app_dirent entry;
    memset(&entry,0,sizeof(entry));
    r=fd_readdir(fd,&entry.inode,entry.name);
    if(r==1)memcpy(buffer,&entry,sizeof(entry));
  } else if(op==APP_CLOSE) {
    r=fd_close(fd);
    cp32_app_fds[slot]=0;p->cloexec&=~(1U<<slot);
  } else if(op==APP_READ) {
    char data[64];
    if(arg>sizeof(data))return -22;
    r=fd_read(fd,data,arg);
    if(r>0)memcpy(buffer,data,r);
  } else if(op>=APP_SEEK_SET && op<=APP_SEEK_END) {
    r=fd_seek(fd,(int)arg,op-APP_SEEK_SET,&position);
    if(!r)return position;
    if(r==-SUPER_INVALID)return -22;
  } else return -22;
  return r<0 ? fs_errno(r) : r;
}

/* Exec loader owns a private descriptor, outside the application fd namespace. */
FS_TEXT int fproc_exec_open(struct cp32_fproc *p,cp32_disk_reader read,unsigned capacity,const char *name,unsigned *size)
{
  char path[256];struct minix_stat info;int r,fd;
  if(!p->pid)return -9;
  if(!*name)return -2;
  r=minix_abspath(p->cwd,name,path);if(r)return fs_errno(r);
  fd=fd_open_mode(read,0,capacity,path,O_RDONLY,0);
  if(fd<0)return fd==-FILE_IS_DIR ? -13:fs_errno(fd);
  r=fd_fstat(fd,&info);
  if(r || (info.mode&0170000)!=0100000 || !(info.mode&0111) || !(info.mode&0444)){fd_close(fd);return r ? -5:-13;}
  *size=info.size;
  if(fd_mark_exec(fd)) { fd_close(fd); return -9; }
  return fd;
}

/* Kernel supplies the fixed application address range before FS dispatch. */
FS_TEXT int fproc_validate(unsigned op,char *buffer,unsigned n,uintptr_t base,uintptr_t top)
{
  uintptr_t p=(uintptr_t)buffer;
  if(op==APP_TIME || op==APP_STIME) {
    if(n!=4 || (p&3) || p<base || p>top || 4>top-p)return -14;
    return 0;
  }
  if(op==APP_UTIME) {
    if(n!=sizeof(struct cp32_app_utime_request))return -22;
    if((p&3) || p<base || p>top || n>top-p)return -14;
    if(buffer[255] || ((struct cp32_app_utime_request *)buffer)->current>1)return -22;
    return 0;
  }
  if(op==APP_PIPE) {
    if(n!=sizeof(struct cp32_app_pipe_request) || (p&3) || p<base || p>top || n>top-p)return -22;
    return 0;
  }
  if((op==APP_SYNC || op==APP_FSYNC) && (buffer || n))return -22;
  if((op>APP_UTIME && op!=APP_PIPE) || op==APP_EXEC) return -22;
  if(op==APP_FSINFO || op==APP_PREAD || op==APP_PWRITE || op==APP_OPEN || op==APP_OPENDIR || op==APP_READ ||
     op==APP_FSTAT || op==APP_READDIR || op==APP_STAT ||
     op==APP_OPEN_MODE || op==APP_MKDIR || op==APP_CHMOD || op==APP_RENAME || op==APP_LINK || op==APP_RENAME_NOREPLACE || op==APP_WRITE || op==APP_CHDIR || op==APP_GETCWD || op==APP_UNLINK || op==APP_RMDIR) {
    if((op==APP_GETCWD || op==APP_CHDIR) && (!n || n>256))return -22;
    if((op==APP_OPEN || op==APP_OPENDIR || op==APP_UNLINK || op==APP_RMDIR) && (!n || n>256)) return -36;
    if((op==APP_READ || op==APP_WRITE) && n>64) return -22;
    if((op==APP_OPEN_MODE || op==APP_MKDIR || op==APP_CHMOD) && (n!=sizeof(struct cp32_app_open_request) || (p&3)))return -22;
    if((op==APP_PREAD || op==APP_PWRITE) && (n!=sizeof(struct cp32_app_position_request) || (p&3)))return -22;
    if(op==APP_FSINFO && n!=sizeof(struct cp32_app_fsinfo))return -22;
    if(op==APP_FSTAT && n!=sizeof(struct cp32_app_stat))return -22;
    if(op==APP_READDIR && n!=sizeof(struct cp32_app_dirent))return -22;
    if(op==APP_STAT && n!=sizeof(struct cp32_app_stat_request))return -22;
    if((op==APP_RENAME || op==APP_LINK || op==APP_RENAME_NOREPLACE) && n!=sizeof(struct cp32_app_link_request))return -22;
    if(n && (p<base || p>top || n>top-p)) return -14;
    if((op==APP_OPEN || op==APP_OPENDIR || op==APP_CHDIR || op==APP_UNLINK || op==APP_RMDIR) && buffer[n-1]) return -22;
    if((op==APP_RENAME || op==APP_LINK || op==APP_RENAME_NOREPLACE) && (buffer[255] || buffer[511]))return -36;
    if(op==APP_STAT && buffer[255])return -36;
    if((op==APP_OPEN_MODE || op==APP_MKDIR || op==APP_CHMOD) && buffer[255])return -22;
  }
  return 0;
}
