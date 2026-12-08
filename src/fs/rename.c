/* Only the shell retains canonical display strings. Process roots and
 * working directories refer to inodes across a successful directory move. */
#include "fproc.h"
#include <string.h>
#if !CP32_ROOT_RAM
CP32_FS_TEXT static int rebase(char *cwd,const char *old,const char *next,int commit)
{
  unsigned a=0,b=0,n=0,i;
  if(!cwd)return 0;
  while(old[a])a++;while(next[b])b++;while(cwd[n])n++;
  if(n<a || (cwd[a] && cwd[a]!='/'))return 0;
  for(i=0;i<a;i++)if(cwd[i]!=old[i])return 0;
  if(b+n-a>255)return -CP32_FILE_NAME;
  if(commit) {
    if(b>a)for(i=n+1;i>a;i--)cwd[b+i-a-1]=cwd[i-1];
    else for(i=a;i<=n;i++)cwd[b+i-a]=cwd[i];
    for(i=0;i<b;i++)cwd[i]=next[i];
  }
  return 0;
}
/* Build a physical spelling only to maintain the shell's display state.
 * The actual mutation consumes the inode and leaf returned by lookup. */
CP32_FS_TEXT static int entry_path(cp32_disk_reader read,unsigned capacity,
    const struct cp32_fs_target *target,char path[256])
{
  int r=cp32_fs_getcwd(read,capacity,1,target->parent,path,256);
  return r ? r:cp32_minix_abspath(path,target->name,path);
}
CP32_FS_TEXT int cp32_fs_move_display(cp32_disk_reader read,cp32_disk_writer write,
    unsigned capacity,const struct cp32_fs_target *source,const struct cp32_fs_target *dest,
    struct cp32_fs_shell_paths *paths)
{
  char old[256],next[256];int r;
  r=entry_path(read,capacity,source,old);if(r)return r;
  r=entry_path(read,capacity,dest,next);if(r)return r;
  r=rebase(paths->cwd,old,next,0);if(r)return r;
  r=rebase(paths->previous,old,next,0);if(r)return r;
  r=cp32_fs_move_at(read,write,capacity,source,dest);if(r)return r;
  rebase(paths->cwd,old,next,1);rebase(paths->previous,old,next,1);
  return 0;
}
#endif
