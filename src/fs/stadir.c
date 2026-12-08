/* MINIX stadir.c:do_stat/stat_inode responsibilities. Read-only metadata
 * helper, not the descriptor/syscall ABI. Decode disk fields for Xtensa. */
#include "fs.h"
#include <string.h>

CP32_FS_TEXT int cp32_fs_stat_inode(cp32_disk_reader read,
    const struct cp32_minix_super *super, unsigned number, struct cp32_minix_stat *out)
{
  struct cp32_minix_stat next;
  unsigned char raw[64];
  int result;
  if (!out || !read || !number || number>super->ninodes) return -CP32_SUPER_INVALID;
  result = cp32_fs_allocated(read, 2048, number, super->swapped);
  if (result) return result;
  if (read((2 + super->imap_blocks + super->zmap_blocks)*1024 + (number-1)*64,
           (char *)raw, sizeof(raw)) != sizeof(raw)) return -CP32_SUPER_IO;
  next.inode = number;
  next.mode = cp32_fs_u16(raw, super->swapped);
  next.links = cp32_fs_u16(raw+2, super->swapped);
  next.uid = cp32_fs_u16(raw+4, super->swapped);
  next.gid = cp32_fs_u16(raw+6, super->swapped);
  next.size = cp32_fs_u32(raw+8, super->swapped);
  next.atime = cp32_fs_u32(raw+12, super->swapped);
  next.mtime = cp32_fs_u32(raw+16, super->swapped);
  next.ctime = cp32_fs_u32(raw+20, super->swapped);
  if ((!next.links && ((next.mode&0170000)!=0100000 || !cp32_fd_inode_open(read,number))) || next.size > super->max_size) return -CP32_SUPER_INVALID;
  /* Metadata inspection does not require reading a file's data zones. */
  if ((next.mode & 0170000) != 0100000 && (next.mode & 0170000) != 0040000)
    return -CP32_SUPER_UNSUPPORTED;
  *out = next;
  return 0;
}

CP32_FS_TEXT int cp32_minix_stat(cp32_disk_reader read, unsigned capacity,
    const char *path, struct cp32_minix_stat *out)
{
  struct cp32_minix_super super;
  unsigned number;
  int result;
  if(!out) return -CP32_SUPER_INVALID;
  result=cp32_fs_resolve_path(read,capacity,path,&super,&number);
  return result ? result : cp32_fs_stat_inode(read,&super,number,out);
}

/* MINIX do_fstat: use the open inode, never the current pathname or offset. */
CP32_FS_TEXT int cp32_fd_fstat(int fd,struct cp32_minix_stat *out)
{
  const struct cp32_minix_file *file=cp32_fd_file(fd);
  if(!file) return -CP32_FILE_BAD_FD;
  return cp32_fs_stat_inode(file->read,&file->super,file->inode,out);
}

/* Collect this directory's parent and the name by which it links back to
 * child. The latter is omitted for the starting cwd. */
CP32_FS_TEXT static int cwd_links(struct cp32_minix_dir *dir,unsigned self,unsigned child,
                                 unsigned *parent,char component[15])
{
  unsigned ino,dot=0,matched_at=0;
  char name[15];int r;
  *parent=0;
  while((r=cp32_minix_root_next(dir,&ino,name))>0) {
    if(!strcmp(name,".")) {
      if(dot || ino!=self)return -CP32_SUPER_INVALID;
      dot=ino;
    } else if(!strcmp(name,"..")) {
      if(*parent)return -CP32_SUPER_INVALID;
      *parent=ino;
    } else if(child && ino==child) {
      if(matched_at)return -CP32_SUPER_INVALID;
      memcpy(component,name,15);matched_at=dir->position;
    }
  }
  if(r)return r;
  if(!dot || !*parent || (self==1 && *parent!=1))return -CP32_SUPER_INVALID;
  if(!child)return 0;
  if(!matched_at)return -CP32_FILE_NOT_FOUND;
  /* An earlier duplicate name must not make the returned path resolve to
   * another inode. Directory lookup selects the first matching entry. */
  dir->position=0;
  while(dir->position<matched_at) {
    r=cp32_minix_root_next(dir,&ino,name);if(r<=0)return r ? r:-CP32_SUPER_INVALID;
    if(!strcmp(name,component))return ino==child ? 0:-CP32_SUPER_INVALID;
  }
  return -CP32_SUPER_INVALID;
}

/* A directory edge inside a changed root must agree in both directions.
 * Regular files may have several hard links and carry no parent pointer. */
CP32_FS_TEXT int cp32_fs_check_dir_edge(cp32_disk_reader read,const struct cp32_minix_super *super,
    unsigned parent,unsigned child,int upward)
{
  unsigned back,self=upward ? parent:child;
  struct cp32_minix_dir dir;
  char name[15];
  int r;
  if(parent==child)return -CP32_SUPER_INVALID;
  r=cp32_fs_open_directory(read,super,self,&dir);
  if(!upward && r==-CP32_FILE_NOT_DIR)return 0;
  if(r)return r;
  r=cwd_links(&dir,self,upward ? child:0,&back,name);
  if(r)return r==-CP32_FILE_NOT_FOUND ? -CP32_SUPER_INVALID:r;
  return upward || back==parent ? 0:-CP32_SUPER_INVALID;
}

/* MINIX libc getcwd walks dot-dot and finds each child's entry in its parent.
 * CP32 performs that walk on held inode numbers without changing the cwd. */
CP32_FS_TEXT int cp32_fs_getcwd(cp32_disk_reader read,unsigned capacity,unsigned root,
                               unsigned cwd,char *out,unsigned size)
{
  struct cp32_minix_super super;
  struct cp32_minix_dir dir;
  char path[CP32_MINIX_PATH_MAX+1],component[15];
  unsigned at=CP32_MINIX_PATH_MAX,child=0,parent,n,anchor=cwd,steps=0,span=1;
  int overlong=0,r;
  if(!out || !root || !cwd)return -CP32_SUPER_INVALID;
  r=cp32_minix_super_read(read,capacity,&super);if(r)return -r;
  if(root!=cwd){r=cp32_fs_open_directory(read,&super,root,&dir);if(r)return r;}
  path[at]=0;
  for(;;) {
    r=cp32_fs_open_directory(read,&super,cwd,&dir);if(r)return r;
    r=cwd_links(&dir,cwd,child,&parent,component);if(r)return r;
    if(child && !overlong) {
      for(n=0;component[n];n++){}
      if(n+1>at)overlong=1;
      else {at-=n;memcpy(path+at,component,n);path[--at]='/';}
    }
    if(cwd==root)break;
    if(cwd==1)return -CP32_FILE_NOT_FOUND;
    /* Detect a cyclic parent chain with a checkpoint at powers of two. */
    if(parent==anchor)return -CP32_SUPER_INVALID;
    if(++steps==span){anchor=parent;steps=0;span*=2;}
    child=cwd;cwd=parent;
  }
  if(overlong)return -CP32_FILE_NAME;
  if(at==CP32_MINIX_PATH_MAX)path[--at]='/';
  n=sizeof(path)-at;
  if(n>size)return -CP32_FILE_RANGE;
  memcpy(out,path+at,n);return 0;
}

/* MINIX do_chdir/change responsibility for the single read-only command
 * client. Publish cwd only after directory validation; no credentials yet. */
CP32_FS_TEXT int cp32_minix_chdir(cp32_disk_reader read, unsigned capacity,
                                  char *cwd, const char *path)
{
  char full[CP32_MINIX_PATH_MAX+1], canonical[CP32_MINIX_PATH_MAX+1];
  struct cp32_minix_dir dir, checked;
  unsigned i=0, n=1, start, length, j;
  int result=cp32_minix_abspath(cwd,path,full);
  if (result) return result;
  result=cp32_minix_dir_open(read,capacity,full,&dir);
  if (result) return result;
  canonical[0]='/';
  while(full[i]) {
    while(full[i]=='/') i++;
    start=i;
    while(full[i] && full[i]!='/') i++;
    length=i-start;
    if (!length || (length==1 && full[start]=='.')) continue;
    if (length==2 && full[start]=='.' && full[start+1]=='.') {
      while(n>1 && canonical[n-1]!='/') n--;
      if(n>1) n--;
    } else {
      if(n>1) canonical[n++]='/';
      for(j=0;j<length;j++) canonical[n++]=full[start+j];
    }
  }
  canonical[n]=0;
  /* The display path must describe the same inode on malformed dot entries. */
  {
    struct cp32_minix_super super;
    unsigned original, normalized;
    result=cp32_fs_resolve_path(read,capacity,full,&super,&original);
    if(result) return result;
    result=cp32_fs_resolve_path(read,capacity,canonical,&super,&normalized);
    if(result) return result;
    if(original!=normalized) return -CP32_SUPER_INVALID;
  }
  result=cp32_minix_dir_open(read,capacity,canonical,&checked);
  if(result) return result;
  for(i=0;i<=n;i++) cwd[i]=canonical[i];
  return 0;
}
