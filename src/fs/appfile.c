/* Application FS requests use an explicitly selected process record.
 * Pointer spans are validated at the kernel IPC boundary before dispatch. */
#include "fproc.h"
#include "../apps/hello/abi.h"
#include <string.h>
CP32_FS_TEXT int cp32_fs_errno(int r)
{
  switch(-r) {
    case CP32_FILE_RANGE:return -34;
    case CP32_FILE_BUSY:return -16;
    case CP32_FILE_NOT_EMPTY:return -39;
    case CP32_FILE_NOT_FOUND:return -2;
    case CP32_FILE_IS_DIR:return -21;
    case CP32_FILE_NOT_DIR:return -20;
    case CP32_FILE_NAME:return -36;
    case CP32_FILE_BAD_FD:return -9;
    case CP32_FILE_LIMIT:return -24;
    case CP32_FILE_EXISTS:return -17;
    case CP32_FILE_NOSPACE:return -28;
    case CP32_FILE_ACCESS:return -13;
    case CP32_FILE_PERM:return -1;
    case CP32_FILE_BIG:return -27;
    case CP32_FILE_LINK_LIMIT:return -31;
    case CP32_FILE_READONLY:return -30;
    case CP32_SUPER_INVALID:return -22;
    case CP32_SUPER_UNSUPPORTED:return -38;
    default:return -5;
  }
}

static int terminal_dot(const char *name)
{
  unsigned end=0,start;
  while(name[end])end++;
  while(end && name[end-1]=='/')end--;
  start=end;while(start && name[start-1]!='/')start--;
  return (end-start==1 && name[start]=='.') ||
         (end-start==2 && name[start]=='.' && name[start+1]=='.');
}

/* MINIX directory entries are identified by their searched parent and final
 * name. An executable's I/O buffer is pinned until the serialized FS call ends. */
enum entry_use { LINK_SOURCE, UNLINK_FILE, REMOVE_DIRECTORY, REMOVE_ENTRY, ADD_ENTRY, REPLACE_ENTRY };
struct entry_info {struct cp32_fs_target target;unsigned inode,mode;};

CP32_FS_TEXT static int check_entry(struct cp32_fproc *p,cp32_disk_reader read,
    unsigned capacity,const char *name,enum entry_use use,struct entry_info *entry)
{
  const struct cp32_fs_credentials ids={p->euid,p->egid};
  struct cp32_minix_super super;struct cp32_minix_stat st;
  int r=cp32_fs_lookup_as(read,capacity,p->root_inode,p->cwd_inode,name,&ids,&super,&st,&entry->target);
  if(r) {
    if(r!=-CP32_FILE_NOT_FOUND || !entry->target.parent || (use!=ADD_ENTRY && use!=REPLACE_ENTRY))return r;
    entry->inode=0;entry->mode=0;
  } else {
    entry->inode=st.inode;entry->mode=st.mode;
    if(use==ADD_ENTRY)return -CP32_FILE_EXISTS;
    if(use==REMOVE_DIRECTORY) {
      if(terminal_dot(name))return -CP32_SUPER_INVALID;
      if((st.mode&0170000)!=0040000)return -CP32_FILE_NOT_DIR;
    }
    if((use==LINK_SOURCE || use==UNLINK_FILE) && (st.mode&0170000)==0040000 && ids.uid)
      return -CP32_FILE_PERM;
    if(use==LINK_SOURCE)return 0;
    if(st.inode==1 || (!entry->target.parent && st.inode==p->root_inode))return -CP32_FILE_BUSY;
  }
  if(!entry->target.parent)return -CP32_FILE_NAME;
  r=cp32_fs_stat_inode(read,&super,entry->target.parent,&st);
  if(r)return r;
  return cp32_fs_allowed(st.mode,st.uid,st.gid,&ids,3) ? 0:-CP32_FILE_ACCESS;
}

CP32_FS_TEXT int cp32_fproc_move(struct cp32_fproc *p,struct cp32_fproc *other,
    struct cp32_fs_shell_paths *paths,cp32_disk_reader read,cp32_disk_writer write,
    unsigned capacity,const char *source,const char *dest)
{
  struct entry_info old,next;
  int r=check_entry(p,read,capacity,source,REMOVE_ENTRY,&old);
  if(r)return r;
  r=check_entry(p,read,capacity,dest,REPLACE_ENTRY,&next);if(r)return r;
  if(terminal_dot(source) || terminal_dot(dest))return -CP32_SUPER_INVALID;
#if CP32_ROOT_RAM
  (void)other;(void)paths;(void)write;
  return -CP32_FILE_READONLY;
#else
  if(!write)return -CP32_FILE_READONLY;
  if(old.inode==next.inode)return 0;
  if((next.mode&0170000)==0040000 && cp32_fproc_dir_busy(next.inode,p,other))return -CP32_FILE_BUSY;
  if(paths && (old.mode&0170000)==0040000)
    return cp32_fs_move_display(read,write,capacity,&old.target,&next.target,paths);
  return cp32_fs_move_at(read,write,capacity,&old.target,&next.target);
#endif
}

CP32_FS_TEXT int cp32_fproc_rmdir(struct cp32_fproc *p,const struct cp32_fproc *other,
    cp32_disk_reader read,cp32_disk_writer write,unsigned capacity,const char *name)
{
  struct entry_info entry;
  int r=check_entry(p,read,capacity,name,REMOVE_DIRECTORY,&entry);
  if(r)return cp32_fs_errno(r);
#if CP32_ROOT_RAM
  (void)other;(void)write;return -30;
#else
  if(!write)return -30;
  if(cp32_fproc_dir_busy(entry.inode,p,other))return -16;
  r=cp32_fs_remove_at(read,write,capacity,&entry.target,p->cwd_inode);
  return r ? cp32_fs_errno(r):0;
#endif
}

CP32_FS_TEXT int cp32_fproc_namespace_op(unsigned op)
{
  return op==CP32_APP_MKDIR || op==CP32_APP_RMDIR || op==CP32_APP_UNLINK ||
         op==CP32_APP_LINK || op==CP32_APP_RENAME || op==CP32_APP_RENAME_NOREPLACE;
}

CP32_FS_TEXT int cp32_fproc_namespace(struct cp32_fproc *p,struct cp32_fproc *guard,
    struct cp32_fs_shell_paths *paths,cp32_disk_reader read,cp32_disk_writer write,
    unsigned capacity,unsigned op,void *buffer)
{
  const char *destination=buffer;
  enum entry_use use;
  struct entry_info old,next;
  unsigned mode=0;
  int r;
  if(!p->pid)return -9;
  if(!buffer)return -14;
  if(op==CP32_APP_RMDIR)return cp32_fproc_rmdir(p,guard,read,write,capacity,destination);
  if(op==CP32_APP_MKDIR) {
    const struct cp32_app_open_request *q=buffer;
    if(q->flags)return -22;
    destination=q->path;mode=q->mode;use=ADD_ENTRY;
  } else if(op==CP32_APP_UNLINK)use=UNLINK_FILE;
  else if(op==CP32_APP_RENAME || op==CP32_APP_RENAME_NOREPLACE || op==CP32_APP_LINK) {
    const struct cp32_app_link_request *q=buffer;
    if(op==CP32_APP_RENAME) {
      r=cp32_fproc_move(p,guard,paths,read,write,capacity,q->source,q->destination);
      return r ? cp32_fs_errno(r):0;
    }
    r=check_entry(p,read,capacity,q->source,op==CP32_APP_LINK ? LINK_SOURCE:REMOVE_ENTRY,&old);
    if(r)return cp32_fs_errno(r);
    destination=q->destination;use=op==CP32_APP_LINK ? ADD_ENTRY:REPLACE_ENTRY;
  } else return -22;
  r=check_entry(p,read,capacity,destination,use,&next);if(r)return cp32_fs_errno(r);
#if CP32_ROOT_RAM
  (void)mode;return -30;
#else
  if(!write)return -30;
  if(op==CP32_APP_MKDIR)
    r=cp32_fs_create_at(read,write,capacity,&next.target,0040000|(mode&~p->mask&0777),p->euid,p->egid,0);
  else if(op==CP32_APP_UNLINK)r=cp32_fs_remove_at(read,write,capacity,&next.target,0);
  else if(op==CP32_APP_LINK)r=cp32_fs_link_at(read,write,capacity,old.inode,&next.target);
  else r=cp32_fs_rename_at(read,write,capacity,&old.target,&next.target);
  return r ? cp32_fs_errno(r):0;
#endif
}

/* Executable bytes belong to the loader; only execute permission is needed.
 * opendir checks read permission on the final directory. In either case
 * bind the descriptor to the exact inode that passed the permission check. */
CP32_FS_TEXT static int open_typed(struct cp32_fproc *p,cp32_disk_reader read,
    unsigned capacity,const char *path,unsigned type,unsigned wanted,struct cp32_exec_file *image)
{
  const struct cp32_fs_credentials ids={p->euid,p->egid};
  struct cp32_minix_super super;
  struct cp32_minix_stat st;
  int r=cp32_fs_lookup_as(read,capacity,p->root_inode,p->cwd_inode,path,&ids,&super,&st,0);
  if(r)return cp32_fs_errno(r);
  if((st.mode&0170000)!=type)return type==0040000 ? -20:-13;
  if(!cp32_fs_allowed(st.mode,st.uid,st.gid,&ids,wanted))return -13;
  r=cp32_fd_open_inode(read,&super,st.inode);
  if(r<0)return cp32_fs_errno(r);
  if(image) {
    image->size=st.size;image->mode=st.mode;image->uid=st.uid;image->gid=st.gid;
  }
  return r;
}

/* MINIX protect.c: chmod follows the effective owner; chown by a regular
 * user may only select that user's effective group on an owned inode. */
CP32_FS_TEXT static int set_protection(struct cp32_fproc *p,cp32_disk_reader read,
    cp32_disk_writer write,unsigned capacity,const char *name,int fd,unsigned op,
    unsigned value,unsigned group)
{
  const struct cp32_fs_credentials ids={p->euid,p->egid};
  struct cp32_minix_super super;struct cp32_minix_stat st;
  unsigned mode,uid,gid;
  int r;
  if(op==CP32_APP_CHOWN) {
    if(value>65535 || group>65535)return -22;
  } else if(value&~CP32_FS_ALL_MODES)return -22;
  cp32_cache_invalidate();
  if(op==CP32_APP_FCHMOD) {
    const struct cp32_minix_file *file=cp32_fd_file(fd);
    if(!file)return -9;
    super=file->super;read=file->read;
    r=cp32_fs_stat_inode(read,&super,file->inode,&st);
  } else r=cp32_fs_lookup_as(read,capacity,p->root_inode,p->cwd_inode,name,&ids,&super,&st,0);
  if(r)return cp32_fs_errno(r);
  if(op==CP32_APP_CHOWN) {
    if(!write)return -30;
    if(p->euid && (st.uid!=p->euid || value!=st.uid || group!=p->egid))return -1;
    uid=value;gid=group;mode=st.mode&~06000U;
  } else {
    if(p->euid && p->euid!=st.uid)return -1;
    if(!write)return -30;
    if(p->euid && p->egid!=st.gid)value&=~02000U;
    mode=(st.mode&~07777U)|value;uid=st.uid;gid=st.gid;
  }
#if CP32_ROOT_RAM
  (void)mode;(void)uid;(void)gid;return -30;
#else
  r=cp32_fs_set_attrs(read,write,&super,&st,mode,uid,gid);
  return r ? cp32_fs_errno(r):0;
#endif
}

CP32_FS_TEXT int cp32_fproc_file(struct cp32_fproc *p,cp32_disk_reader read,cp32_disk_writer write,unsigned capacity,unsigned op,int fd,void *buffer,unsigned arg)
{
  int r,slot;
  int *cp32_app_fds=p->fds;
  unsigned position;
  if(!p->pid)return -9;
  if(op==CP32_APP_SYNC)return 0; /* device completion is brokered by FS */
  if(op==CP32_APP_ACCESS) {
    struct cp32_fs_credentials real={p->uid,p->gid};
    r=cp32_minix_access(read,capacity,p->root_inode,p->cwd_inode,buffer,&real,(unsigned)fd,write!=0);
    return r ? cp32_fs_errno(r):0;
  }
  if(op==CP32_APP_FSINFO) {
    struct cp32_minix_space info;
    typedef char layout[(sizeof(info)==sizeof(struct cp32_app_fsinfo)) ? 1:-1];
    (void)sizeof(layout);
    r=cp32_minix_space_read(read,capacity,&info);
    if(!r)memcpy(buffer,&info,sizeof(info));
    return r ? cp32_fs_errno(r):0;
  }
  if(op==CP32_APP_DUPFD) {
    r=cp32_fproc_dupfd(p,fd,arg);return r<0 ? cp32_fs_errno(r):r;
  }
  if(op==CP32_APP_DUP2) {
    if(arg>=CP32_FPROC_FDS)return -9;
    r=cp32_fproc_dup2(p,fd,(int)arg);return r<0 ? cp32_fs_errno(r):r;
  }
  if(cp32_fproc_namespace_op(op))
    return cp32_fproc_namespace(p,0,0,read,write,capacity,op,buffer);
  if(op==CP32_APP_CHOWN)
    return set_protection(p,read,write,capacity,buffer,-1,op,(unsigned)fd,arg);
  if(op==CP32_APP_CHMOD) {
    const struct cp32_app_open_request *q=buffer;
    if(q->flags)return -22;
    return set_protection(p,read,write,capacity,q->path,-1,op,q->mode,0);
  }
  if(op==CP32_APP_CHDIR || op==CP32_APP_CHROOT) {
    r=op==CP32_APP_CHDIR ? cp32_fproc_chdir(p,read,capacity,buffer):cp32_fproc_chroot(p,read,capacity,buffer);
    return r ? cp32_fs_errno(r):0;
  }
  if(op==CP32_APP_GETCWD) {
    r=cp32_fs_getcwd(read,capacity,p->root_inode,p->cwd_inode,buffer,arg);
    return r ? cp32_fs_errno(r):0;
  }
  if(op==CP32_APP_UMASK) {
    unsigned old=p->mask;p->mask=arg&0777;return old;
  }
  if(op>=CP32_APP_GETFD && op<=CP32_APP_SETFL) {
    r=cp32_fproc_flags(p,fd,CP32_F_GETFD+op-CP32_APP_GETFD,arg);
    return r<0 ? cp32_fs_errno(r):r;
  }
  if(op==CP32_APP_STAT) {
    const struct cp32_fs_credentials ids={p->euid,p->egid};
    struct cp32_minix_super super;
    struct cp32_minix_stat info;
    r=cp32_fs_lookup_as(read,capacity,p->root_inode,p->cwd_inode,buffer,&ids,&super,&info,0);
    if(!r)memcpy((char *)buffer+256,&info,sizeof(info));
    return r ? cp32_fs_errno(r):0;
  }
  if(op==CP32_APP_OPEN_MODE || op==CP32_APP_OPEN || op==CP32_APP_OPENDIR) {
    const struct cp32_app_open_request *request=buffer;
    const struct cp32_fs_credentials ids={p->euid,p->egid};
    const char *path=op==CP32_APP_OPEN_MODE ? request->path:buffer;
    unsigned flags=op==CP32_APP_OPEN_MODE ? request->flags:CP32_O_RDONLY;
    unsigned mode=op==CP32_APP_OPEN_MODE ? request->mode&~p->mask:0;
    if(!*path)return -2;
    for(slot=0;slot<CP32_FPROC_FDS;slot++)if(!cp32_app_fds[slot])break;
    if(slot==CP32_FPROC_FDS)return -24;
    if(op==CP32_APP_OPENDIR) {
      fd=open_typed(p,read,capacity,path,0040000,4,0);
      if(fd<0)return fd;
    } else {
      fd=cp32_fd_open_mode_as(read,write,capacity,p->root_inode,p->cwd_inode,path,flags,mode,&ids);
      if(fd<0)return cp32_fs_errno(fd);
    }
    cp32_app_fds[slot]=fd+1;p->cloexec&=~(1U<<slot);return slot;
  }
  if(op==CP32_APP_DUP) {
    r=cp32_fproc_dupfd(p,fd,0);return r<0 ? cp32_fs_errno(r):r;
  }
  if(op==CP32_APP_CLOSE) {
    r=cp32_fproc_close(p,fd);return r ? cp32_fs_errno(r):0;
  }
  r=cp32_fproc_handle(p,fd);if(!r)return -9;
  if(r<0) {
    if((op>=CP32_APP_SEEK_SET && op<=CP32_APP_SEEK_END) || op==CP32_APP_PREAD || op==CP32_APP_PWRITE)return -29;
    if(op==CP32_APP_FSYNC)return -22;
    if(op==CP32_APP_READDIR)return -20;
    if(op==CP32_APP_READ || op==CP32_APP_WRITE)return -9; /* TTY I/O is handled by the FS/TTY bridge. */
    return -38;
  }
  fd=r-1;
  if(op==CP32_APP_FSYNC)return cp32_fd_file(fd) ? 0:-9;
  if(op==CP32_APP_PREAD || op==CP32_APP_PWRITE) {
    struct cp32_app_position_request *q=buffer;char data[64];
    if(q->count>64 || q->offset>0x7fffffffU || q->count>0x7fffffffU-q->offset)return -22;
    if(op==CP32_APP_PWRITE) {
      if(q->count)memcpy(data,q->data,q->count);
      r=cp32_fd_pwrite(fd,data,q->count,q->offset);
    } else {
      r=cp32_fd_pread(fd,data,q->count,q->offset);
      if(r>0)memcpy(q->data,data,r);
    }
  } else if(op==CP32_APP_FCHMOD) {
    return set_protection(p,read,write,capacity,0,fd,op,arg,0);
  } else if(op==CP32_APP_FTRUNCATE) {
    if(arg>0x7fffffffU)return -22;
    r=cp32_fd_truncate(fd,arg);
  } else if(op==CP32_APP_WRITE) {
    char data[64];if(arg>64)return -22;
    if(arg)memcpy(data,buffer,arg);
    r=cp32_fd_write(fd,data,arg);
  } else if(op==CP32_APP_FSTAT) {
    struct cp32_minix_stat info;
    r=cp32_fd_fstat(fd,&info);
    if(!r)memcpy(buffer,&info,sizeof(info));
  } else if(op==CP32_APP_READDIR) {
    struct cp32_app_dirent entry;
    memset(&entry,0,sizeof(entry));
    r=cp32_fd_readdir(fd,&entry.inode,entry.name);
    if(r==1)memcpy(buffer,&entry,sizeof(entry));
  } else if(op==CP32_APP_READ) {
    char data[64];
    if(arg>sizeof(data))return -22;
    r=cp32_fd_read(fd,data,arg);
    if(r>0)memcpy(buffer,data,r);
  } else if(op>=CP32_APP_SEEK_SET && op<=CP32_APP_SEEK_END) {
    r=cp32_fd_seek(fd,(int)arg,op-CP32_APP_SEEK_SET,&position);
    if(!r)return position;
    if(r==-CP32_SUPER_INVALID)return -22;
  } else return -22;
  return r<0 ? cp32_fs_errno(r) : r;
}

/* Exec loader owns a private descriptor, outside the application fd namespace. */
CP32_FS_TEXT int cp32_fproc_exec_open(struct cp32_fproc *p,cp32_disk_reader read,unsigned capacity,const char *name,struct cp32_exec_file *image)
{
  if(!p->pid)return -9;
  return open_typed(p,read,capacity,name,0100000,1,image);
}

/* Kernel supplies the fixed application address range before FS dispatch. */
CP32_FS_TEXT int cp32_fproc_validate(unsigned op,char *buffer,unsigned n,uintptr_t base,uintptr_t top)
{
  uintptr_t p=(uintptr_t)buffer;
  if(op==CP32_APP_ACCESS || op==CP32_APP_CHOWN || op==CP32_APP_CHROOT) {
    unsigned i;
    if(op==CP32_APP_CHOWN ? n>65535:n!=0)return -22;
    if(p<base || p>=top)return -14;
    for(i=0;i<=CP32_MINIX_PATH_MAX && i<top-p;i++)if(!buffer[i])return 0;
    return i>CP32_MINIX_PATH_MAX ? -36:-14;
  }
  if(op==CP32_APP_TIME || op==CP32_APP_STIME) {
    if(n!=4 || (p&3) || p<base || p>top || 4>top-p)return -14;
    return 0;
  }
  if(op==CP32_APP_UTIME) {
    if(n!=sizeof(struct cp32_app_utime_request))return -22;
    if((p&3) || p<base || p>top || n>top-p)return -14;
    if(buffer[255] || ((struct cp32_app_utime_request *)buffer)->current>1)return -22;
    return 0;
  }
  if((op==CP32_APP_SYNC || op==CP32_APP_FSYNC) && (buffer || n))return -22;
  if(op>CP32_APP_UTIME || op==CP32_APP_EXEC) return -22;
  if(op==CP32_APP_FSINFO || op==CP32_APP_PREAD || op==CP32_APP_PWRITE || op==CP32_APP_OPEN || op==CP32_APP_OPENDIR || op==CP32_APP_READ ||
     op==CP32_APP_FSTAT || op==CP32_APP_READDIR || op==CP32_APP_STAT ||
     op==CP32_APP_OPEN_MODE || op==CP32_APP_MKDIR || op==CP32_APP_CHMOD || op==CP32_APP_RENAME || op==CP32_APP_LINK || op==CP32_APP_RENAME_NOREPLACE || op==CP32_APP_WRITE || op==CP32_APP_CHDIR || op==CP32_APP_GETCWD || op==CP32_APP_UNLINK || op==CP32_APP_RMDIR) {
    if((op==CP32_APP_GETCWD || op==CP32_APP_CHDIR) && (!n || n>256))return -22;
    if((op==CP32_APP_OPEN || op==CP32_APP_OPENDIR || op==CP32_APP_UNLINK || op==CP32_APP_RMDIR) && (!n || n>256)) return -36;
    if((op==CP32_APP_READ || op==CP32_APP_WRITE) && n>64) return -22;
    if((op==CP32_APP_OPEN_MODE || op==CP32_APP_MKDIR || op==CP32_APP_CHMOD) && (n!=sizeof(struct cp32_app_open_request) || (p&3)))return -22;
    if((op==CP32_APP_PREAD || op==CP32_APP_PWRITE) && (n!=sizeof(struct cp32_app_position_request) || (p&3)))return -22;
    if(op==CP32_APP_FSINFO && n!=sizeof(struct cp32_app_fsinfo))return -22;
    if(op==CP32_APP_FSTAT && n!=sizeof(struct cp32_app_stat))return -22;
    if(op==CP32_APP_READDIR && n!=sizeof(struct cp32_app_dirent))return -22;
    if(op==CP32_APP_STAT && n!=sizeof(struct cp32_app_stat_request))return -22;
    if((op==CP32_APP_RENAME || op==CP32_APP_LINK || op==CP32_APP_RENAME_NOREPLACE) && n!=sizeof(struct cp32_app_link_request))return -22;
    if(n && (p<base || p>top || n>top-p)) return -14;
    if((op==CP32_APP_OPEN || op==CP32_APP_OPENDIR || op==CP32_APP_CHDIR || op==CP32_APP_UNLINK || op==CP32_APP_RMDIR) && buffer[n-1]) return -22;
    if((op==CP32_APP_RENAME || op==CP32_APP_LINK || op==CP32_APP_RENAME_NOREPLACE) && (buffer[255] || buffer[511]))return -36;
    if(op==CP32_APP_STAT && buffer[255])return -36;
    if((op==CP32_APP_OPEN_MODE || op==CP32_APP_MKDIR || op==CP32_APP_CHMOD) && buffer[255])return -22;
  }
  return 0;
}
