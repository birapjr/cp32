/* MINIX fs/time.c:do_utime. CP32 writes the V2 timestamp triple synchronously;
 * CLOCK supplies current seconds at the FS broker boundary. No RTC assumption. */
#include "fproc.h"

CP32_FS_TEXT int cp32_fproc_utime(struct cp32_fproc *p,cp32_disk_reader read,
    cp32_disk_writer write,unsigned capacity,const char *name,
    unsigned atime,unsigned mtime,unsigned now,int current)
{
  struct cp32_fs_credentials ids;struct cp32_minix_super super;struct cp32_minix_stat info;
  unsigned values[3],i,j,at;unsigned char raw[12];int r;
  if(!p || !p->pid)return -9;
  if(!name || !*name)return -2;
  if(now>0x7fffffffU || (!current && (atime>0x7fffffffU || mtime>0x7fffffffU)))return -22;
  ids.uid=p->euid;ids.gid=p->egid;
  cp32_cache_invalidate();
  r=cp32_fs_lookup_as(read,capacity,p->root_inode,p->cwd_inode,name,&ids,&super,&info,0);
  if(r)return cp32_fs_errno(r);
  if(!write)return -30;
  if(p->euid && p->euid!=info.uid) {
    if(!current)return -1;
    if(!cp32_fs_allowed(info.mode,info.uid,info.gid,&ids,2))return -13;
  }
  values[0]=current ? now:atime;values[1]=current ? now:mtime;values[2]=now;
  for(i=0;i<3;i++)for(j=0;j<4;j++)raw[i*4+j]=(unsigned char)(values[i]>>(8*(super.swapped ? 3-j:j)));
  at=(2+super.imap_blocks+super.zmap_blocks)*1024+(info.inode-1)*64+12;
  r=write(at,(const char *)raw,sizeof(raw));cp32_cache_invalidate();
  return r==sizeof(raw) ? 0:-5;
}
