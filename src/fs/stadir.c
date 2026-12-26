/* MINIX stadir.c:do_stat/stat_inode responsibilities. Read-only metadata
 * helper, not the descriptor/syscall ABI. Decode disk fields for Xtensa. */
#include "fs.h"

FS_TEXT int fs_stat_inode(cp32_disk_reader read,
    const struct cp32_minix_super *super, unsigned number, struct minix_stat *out)
{
  struct minix_stat next;
  unsigned char raw[64];
  int result;
  if (!out || !read || !number || number>super->ninodes) return -SUPER_INVALID;
  result = fs_allocated(read, 2048, number, super->swapped);
  if (result) return result;
  if (read((2 + super->imap_blocks + super->zmap_blocks)*1024 + (number-1)*64,
           (char *)raw, sizeof(raw)) != sizeof(raw)) return -SUPER_IO;
  next.inode = number;
  next.mode = fs_u16(raw, super->swapped);
  next.links = fs_u16(raw+2, super->swapped);
  next.uid = fs_u16(raw+4, super->swapped);
  next.gid = fs_u16(raw+6, super->swapped);
  next.size = fs_u32(raw+8, super->swapped);
  next.atime = fs_u32(raw+12, super->swapped);
  next.mtime = fs_u32(raw+16, super->swapped);
  next.ctime = fs_u32(raw+20, super->swapped);
  if ((!next.links && ((next.mode&0170000)!=0100000 || !fd_inode_open(read,number))) || next.size > super->max_size) return -SUPER_INVALID;
  /* Metadata inspection does not require reading a file's data zones. */
  if ((next.mode & 0170000) != 0100000 && (next.mode & 0170000) != 0040000)
    return -SUPER_UNSUPPORTED;
  *out = next;
  return 0;
}

FS_TEXT int minix_stat(cp32_disk_reader read, unsigned capacity,
    const char *path, struct minix_stat *out)
{
  struct cp32_minix_super super;
  unsigned number;
  int result;
  if(!out) return -SUPER_INVALID;
  result=fs_resolve_path(read,capacity,path,&super,&number);
  return result ? result : fs_stat_inode(read,&super,number,out);
}

/* MINIX do_fstat: use the open inode, never the current pathname or offset. */
FS_TEXT int fd_fstat(int fd,struct minix_stat *out)
{
  const struct cp32_minix_file *file=fd_file(fd);
  if(!file) return -FILE_BAD_FD;
  return fs_stat_inode(file->read,&file->super,file->inode,out);
}

/* MINIX do_chdir/change responsibility for the single read-only command
 * client. Publish cwd only after directory validation; no credentials yet. */
FS_TEXT int minix_chdir(cp32_disk_reader read, unsigned capacity,
                                  char *cwd, const char *path)
{
  char full[MINIX_PATH_MAX+1], canonical[MINIX_PATH_MAX+1];
  struct cp32_minix_dir dir, checked;
  unsigned i=0, n=1, start, length, j;
  int result=minix_abspath(cwd,path,full);
  if (result) return result;
  result=minix_dir_open(read,capacity,full,&dir);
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
    result=fs_resolve_path(read,capacity,full,&super,&original);
    if(result) return result;
    result=fs_resolve_path(read,capacity,canonical,&super,&normalized);
    if(result) return result;
    if(original!=normalized) return -SUPER_INVALID;
  }
  result=minix_dir_open(read,capacity,canonical,&checked);
  if(result) return result;
  for(i=0;i<=n;i++) cwd[i]=canonical[i];
  return 0;
}
