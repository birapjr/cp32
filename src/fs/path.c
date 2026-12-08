/* MINIX path.c:last_dir/advance/search_dir responsibilities.
 * The walk starts at an explicit inode and checks search before each lookup. */
#include "fs.h"

/* MINIX protect.c:forbidden selects one owner/group/other class. Root
 * can search every directory and execute non-directories with any X bit. */
CP32_FS_TEXT int cp32_fs_allowed(unsigned mode,unsigned uid,unsigned gid,
    const struct cp32_fs_credentials *ids,unsigned wanted)
{
  unsigned rights;
  if(!ids->uid)rights=((mode&0170000)==0040000 || (mode&0111)) ? 7:6;
  else rights=mode>>(ids->uid==uid ? 6:ids->gid==gid ? 3:0);
  return (rights&wanted)==wanted;
}

CP32_FS_TEXT static int walk(cp32_disk_reader read,unsigned capacity,const char *path,
    unsigned root,unsigned current,const struct cp32_fs_credentials *ids,struct cp32_minix_super *super,
    unsigned *number,struct cp32_fs_target *leaf)
{
  struct cp32_minix_dir dir;
  unsigned length, offset = 0, next, start, count, i;
  char entry[15];
  int result;
  if (!path || !*path) return -CP32_FILE_NAME;
  for (length = 0; path[length]; length++)
    if (length == CP32_MINIX_PATH_MAX || path[length] < 0x20 || path[length] > 0x7e)
      return -CP32_FILE_NAME;
  result = cp32_minix_super_read(read, capacity, super);
  if (result) return -result;
  while (offset < length) {
    while (path[offset] == '/') offset++;
    if (offset == length) break;
    start = offset;
    while (path[offset] && path[offset] != '/') offset++;
    count = offset - start;
    if (count > 14) return -CP32_FILE_NAME;
    result = cp32_fs_open_directory_as(read, super, current, &dir, ids);
    if (result) return result;
    while ((result = cp32_minix_root_next(&dir, &next, entry)) > 0) {
      for (i = 0; i < count && entry[i] == path[start+i]; i++) {}
      if (i == count && !entry[i]) break;
    }
    if(result>=0 && leaf && !path[offset]) {
      leaf->name=path+start;
      leaf->parent=current;
    }
    if (result<=0)return result ? result:-CP32_FILE_NOT_FOUND;
    if(count==1 && path[start]=='.') {
      if(next!=current)return -CP32_SUPER_INVALID;
    } else if(count==2 && path[start]=='.' && path[start+1]=='.') {
      if(current==root || current==1)continue;
      if(root!=1) {
        result=cp32_fs_check_dir_edge(read,super,next,current,1);
        if(result)return result;
      }
    } else if(root!=1) {
      result=cp32_fs_check_dir_edge(read,super,current,next,0);
      if(result)return result;
    }
    current=next;
  }
  /* A trailing slash requires a directory, including paths made of slashes. */
  if (path[length-1] == '/') {
    result = cp32_fs_open_directory(read, super, current, &dir);
    if (result) return result;
  }
  *number = current;
  return 0;
}

CP32_FS_TEXT int cp32_fs_resolve_path(cp32_disk_reader read,unsigned capacity,
    const char *path,struct cp32_minix_super *super,unsigned *number)
{
  return walk(read,capacity,path,1,1,0,super,number,0);
}

/* Return the searched parent for a final entry, whether present or absent.
 * A missing intermediate component and a trailing slash leave it at zero. */
CP32_FS_TEXT int cp32_fs_lookup_as(cp32_disk_reader read,unsigned capacity,
    unsigned root,unsigned cwd,const char *path,const struct cp32_fs_credentials *ids,
    struct cp32_minix_super *super,struct cp32_minix_stat *info,struct cp32_fs_target *leaf)
{
  unsigned number;
  int r;
  if(!root || !cwd || !ids)return -CP32_SUPER_INVALID;
  if(leaf){leaf->name=0;leaf->parent=0;}
  if(!path || !*path)return -CP32_FILE_NOT_FOUND;
  r=walk(read,capacity,path,root,*path=='/' ? root:cwd,ids,super,&number,leaf);
  return r ? r:cp32_fs_stat_inode(read,super,number,info);
}

CP32_FS_TEXT int cp32_minix_access(cp32_disk_reader read,unsigned capacity,
    unsigned root,unsigned cwd,const char *path,const struct cp32_fs_credentials *ids,
    unsigned wanted,int writable)
{
  struct cp32_minix_super super;
  struct cp32_minix_stat info;
  int result;
  if(wanted&~7U)return -CP32_SUPER_INVALID;
  result=cp32_fs_lookup_as(read,capacity,root,cwd,path,ids,&super,&info,0);
  if(result)return result;
  if(!cp32_fs_allowed(info.mode,info.uid,info.gid,ids,wanted))return -CP32_FILE_ACCESS;
  return (wanted&2) && !writable ? -CP32_FILE_READONLY:0;
}

CP32_FS_TEXT int cp32_minix_root_next(struct cp32_minix_dir *dir,
                                      unsigned *inode, char name[15])
{
  unsigned char raw[16];
  unsigned zone_bytes, offset, number, i, zone;
  int result;
  if (!dir || !dir->read || !inode || !name) return -CP32_SUPER_INVALID;
  zone_bytes = 1024U << dir->super.log_zone_size;
  while (dir->position < dir->size) {
    if (dir->position / zone_bytes < 7) {
      zone = dir->zones[dir->position / zone_bytes];
    } else {
      struct cp32_minix_file mapping;
      mapping.read=dir->read;
      mapping.super=dir->super;
      mapping.zone_bytes=zone_bytes;
      mapping.indirect=dir->indirect;
      mapping.double_indirect=0;
      for(i=0;i<7;i++) mapping.zones[i]=dir->zones[i];
      result=cp32_fs_read_map(&mapping,dir->position/zone_bytes,&zone);
      if(result) return result;
      if(!zone) return -CP32_SUPER_INVALID; /* directories cannot have holes */
    }
    offset = zone * zone_bytes + dir->position % zone_bytes;
    if (dir->read(offset, (char *)raw, sizeof(raw)) != sizeof(raw))
      return -CP32_SUPER_IO;
    number = cp32_fs_u16(raw, dir->super.swapped);
    if (!number) { dir->position += 16; continue; } /* deleted entry */
    if (number > dir->super.ninodes || !raw[2]) return -CP32_SUPER_INVALID;
    result = cp32_fs_allocated(dir->read, 2048, number, dir->super.swapped);
    if (result) return result;
    for (i = 0; i < 14 && raw[2+i]; i++)
      if (raw[2+i] < 0x20 || raw[2+i] > 0x7e || raw[2+i] == '/')
        return -CP32_SUPER_UNSUPPORTED; /* console-safe names only for now */
    for (i = 0; i < 14; i++) name[i] = (char)raw[2+i];
    name[14] = 0;
    *inode = number;
    dir->position += 16;
    return 1;
  }
  return 0;
}

/* Compose without collapsing dot components: README/.. must still fail
 * during inode traversal. Caller supplies a PATH_MAX+1 byte output buffer. */
CP32_FS_TEXT int cp32_minix_abspath(const char *cwd, const char *path, char *out)
{
  char next[CP32_MINIX_PATH_MAX+1];
  unsigned n=0, i=0;
  if (!cwd || cwd[0]!='/' || !path || !*path || !out) return -CP32_FILE_NAME;
  if (*path!='/') {
    while (cwd[i]) {
      if (n==CP32_MINIX_PATH_MAX) return -CP32_FILE_NAME;
      next[n++]=cwd[i++];
    }
    if (next[n-1]!='/') {
      if (n==CP32_MINIX_PATH_MAX) return -CP32_FILE_NAME;
      next[n++]='/';
    }
  }
  for (i=0;path[i];i++) {
    if (n==CP32_MINIX_PATH_MAX) return -CP32_FILE_NAME;
    next[n++]=path[i];
  }
  next[n]=0;
  for(i=0;i<=n;i++) out[i]=next[i];
  return 0;
}
