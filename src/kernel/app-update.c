/* Optional maintenance utility using MINIX open/truncate/write semantics.
 * In-place replacement: clear execute permission until complete readback.
 * A power cut can leave an incomplete file; the embedded payload allows retry.
 * No heap allocation, private MMIO or application execution is involved. */
#include "app-update.h"

IRAM_EXT static int matches(int fd,const struct cp32_update_entry *entry)
{
  char data[64];unsigned at=0,i;int n;
  while(at<entry->size) {
    n=fd_read(fd,data,entry->size-at>64 ? 64:entry->size-at);
    if(n<0)return n;
    if(!n)return 0;
    for(i=0;i<(unsigned)n;i++)if((unsigned char)data[i]!=entry->bytes[at+i])return 0;
    at+=n;
  }
  return 1;
}
IRAM_EXT int update_one(cp32_disk_reader read,cp32_disk_writer write,
    unsigned capacity,const struct cp32_update_entry *entry)
{
  struct minix_stat st;int r,fd;unsigned at,n;
  if(!entry || !entry->path || !entry->bytes || !entry->size || !write)
    return -SUPER_INVALID;
  r=minix_stat(read,capacity,entry->path,&st);
  if(!r) {
    /* Never truncate a directory or modify another name through a hard link. */
    if((st.mode&0170000)!=0100000 || st.links!=1)return -FILE_BUSY;
    fd=fd_open(read,capacity,entry->path);if(fd<0)return fd;
    r=st.size==entry->size ? matches(fd,entry):0;
    fd_close(fd);if(r<0)return r;
    if(r==1) {
      if((st.mode&0777)==0555)return 1; /* byte-identical, no writes */
      return minix_chmod(read,write,capacity,entry->path,0555);
    }
    r=minix_chmod(read,write,capacity,entry->path,0600);if(r)return r;
  } else if(r!=-FILE_NOT_FOUND)return r;
  fd=fd_open_mode(read,write,capacity,entry->path,
      O_RDWR|O_CREAT|O_TRUNC,0600);
  if(fd<0)return fd;
  for(at=0;at<entry->size;at+=n) {
    n=entry->size-at;if(n>64)n=64;
    r=fd_write(fd,(const char *)entry->bytes+at,n);
    if(r!=(int)n){if(r>=0)r=-SUPER_IO;goto done;}
  }
  r=fd_seek(fd,0,0,0);if(r)goto done;
  r=matches(fd,entry);if(r==1)r=0;else if(!r)r=-SUPER_IO;
done:
  fd_close(fd);
  if(r)return r;
  return minix_chmod(read,write,capacity,entry->path,0555);
}

/* MINIX create-only semantics: never truncate user-maintained documentation.
 * The bounded creator verifies data before publishing the directory entry. */
IRAM_EXT int update_readme(cp32_disk_reader read,cp32_disk_writer write,
    unsigned capacity)
{
  static const char text[]="CP32 MINIX V2 filesystem.\nApplications are in /boot.\n";
  struct minix_stat st;
  int r=minix_stat(read,capacity,"/readme",&st);
  if(!r)return (st.mode&0170000)==0100000 ? 1:-FILE_BUSY;
  if(r!=-FILE_NOT_FOUND)return r;
  r=minix_create(read,write,capacity,"/readme",text,sizeof(text)-1);
  return r<0 ? r:0;
}
