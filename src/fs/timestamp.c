/* MINIX inode.c:update_times / read.c:read_write. The serialized FS binds its
 * mounted device and CLOCK service; host readers and read-only roots opt out.
 * No allocation, interrupt work, or hardware clock assumptions live here. */
#include "fs.h"
static cp32_disk_reader time_reader;
static cp32_disk_writer time_writer;
static int (*time_clock)(unsigned *);
FS_TEXT void fs_time_bind(cp32_disk_reader read,cp32_disk_writer write,
                                  int (*clock)(unsigned *))
{ time_reader=read;time_writer=write;time_clock=clock; }

/* raw points at the 12-byte V2 atime/mtime/ctime tuple. */
FS_TEXT int fs_stamp(cp32_disk_reader read,unsigned char *raw,
                             unsigned swapped,unsigned mask)
{
  unsigned now,i,j;
  if(read!=time_reader || !time_writer || !time_clock)return 0;
  if(time_clock(&now) || now>0x7fffffffU)return -SUPER_IO;
  for(i=0;i<3;i++)if(mask&(1U<<i))
    for(j=0;j<4;j++)raw[4*i+j]=(unsigned char)(now>>(8*(swapped ? 3-j:j)));
  return 0;
}

FS_TEXT int fs_inode_time(cp32_disk_reader read,
    const struct cp32_minix_super *super,unsigned number,unsigned mask)
{
  unsigned char raw[12];unsigned at,previous[3],i;int r;
  if(read!=time_reader || !time_writer || !time_clock)return 0;
  at=(2+super->imap_blocks+super->zmap_blocks)*1024+(number-1)*64+12;
  if(read(at,(char *)raw,12)!=12)return -SUPER_IO;
  for(i=0;i<3;i++)previous[i]=fs_u32(raw+4*i,super->swapped);
  r=fs_stamp(read,raw,super->swapped,mask);if(r)return r;
  /* Repeated small reads in one second do not wear the card unnecessarily. */
  for(i=0;i<3;i++)if(fs_u32(raw+4*i,super->swapped)!=previous[i])break;
  if(i==3)return 0;
  cache_invalidate();r=time_writer(at,(const char *)raw,12);cache_invalidate();
  return r==12 ? 0:-SUPER_IO;
}

FS_TEXT int fs_data_time(struct cp32_minix_file *file,unsigned mask)
{ return fs_inode_time(file->read,&file->super,file->inode,mask); }
