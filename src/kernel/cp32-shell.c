#include "kernel.h"
#include "proc.h"
#include <termios.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include "rootdisk.h"
#include "../fs/fs.h"
#include "../fs/fproc.h"
#include "../lib/posix/dirent.h"
#include "tty.h"
#include "application.h"
#include "../apps/hello/abi.h"
#include <string.h>
#include <minix/com.h>
#include <minix/cp32_mm.h>
#include <minix/callnr.h>
#include <errno.h>
extern int _sendrec(int dest, message *m);
static int cp32_shell_input_fd=-1;
static char cp32_tty_line[64];
static struct cp32_fproc cp32_shell_state={.pid=2,.root_inode=1,.mask=0022,.cwd_inode=1,.fds=CP32_STANDARD_FDS};
static struct cp32_fproc cp32_root_files;
static struct cp32_fproc *cp32_active_files=&cp32_root_files;
#define cp32_app_state (*cp32_active_files)
static struct cp32_fs_shell_paths cp32_shell_paths={.cwd="/"};
#define cp32_shell_cwd cp32_shell_paths.cwd
#define cp32_shell_previous cp32_shell_paths.previous
static unsigned cp32_tty_line_len;
static char cp32_shell_output[256];
static unsigned cp32_shell_output_len;
static int cp32_shell_usb_only;
CP32_IRAM_EXT static int cp32_shell_tty_io(int operation, char *buffer, int count);

/* TTY is the only runtime LCD owner. Batch command output in FS memory,
 * then submit it as one device write, so echo cannot interleave SPI calls. */
CP32_IRAM_EXT static void cp32_shell_flush(void)
{
  int result;
  if (cp32_shell_output_len == 0) return;
  result = cp32_shell_tty_io(DEV_WRITE, cp32_shell_output,
                           cp32_shell_output_len);
  if (result != (int)cp32_shell_output_len)
    panic("shell TTY write failed", result);
  cp32_shell_output_len = 0;
}

CP32_IRAM_EXT static void cp32_shell_display(const char *s)
{
  if(cp32_shell_usb_only)return;
  while (*s) {
    if (cp32_shell_output_len == sizeof(cp32_shell_output)) cp32_shell_flush();
    cp32_shell_output[cp32_shell_output_len++] = *s++;
  }
}

CP32_IRAM_EXT static void cp32_shell_print(const char *s)
{
  lock(); usbj_print(s); unlock();
  cp32_shell_display(s);
}

CP32_IRAM_EXT static void cp32_shell_print_u32(uint32_t value)
{
  char buf[11]; char *p = buf + sizeof(buf) - 1;
  *p = '\0';
  do { *--p = (char)('0' + value % 10); value /= 10; } while (value);
  cp32_shell_print(p);
}

CP32_IRAM_EXT static int cp32_shell_disk_io(int operation, unsigned offset,
                                         char *buffer, int count)
{
  message request;
  int result;
  memset(&request, 0, sizeof(request));
  request.m_type = operation;
  request.DEVICE = RAM_DEV;
  request.PROC_NR = FS_PROC_NR;
  request.POSITION = offset;
  request.COUNT = count;
  request.ADDRESS = buffer;
  if (operation == DEV_WRITE) cp32_cache_invalidate();
  result = _sendrec(MEM, &request);
  if (result != OK) return result;
  if (request.m_source != MEM || request.m_type != TASK_REPLY ||
      request.REP_PROC_NR != FS_PROC_NR || request.REP_STATUS > count) return EIO;
  return request.REP_STATUS;
}

/* Preserve the last sector across this IPC round trip. Static bounded buffers
 * keep the FS call0 stack small; only this single diagnostic client uses them. */
CP32_IRAM_EXT static int cp32_shell_disk_uncached(unsigned offset, char *buffer, int count)
{
  return cp32_shell_disk_io(DEV_READ, offset, buffer, count);
}

CP32_IRAM_EXT static int cp32_shell_disk_read(unsigned offset, char *buffer, int count)
{
  return cp32_cache_read(cp32_shell_disk_uncached,cp32_root_capacity(),
                         offset,buffer,count);
}

/* FS is the only application broker; current trusted credentials still apply. */
CP32_IRAM_EXT static int cp32_shell_clock(int setting,unsigned *seconds)
{
  message m;int r;
  if(setting && *seconds>0x7fffffffU)return -22;
  memset(&m,0,sizeof(m));m.m_type=setting ? SET_TIME:GET_TIME;
  if(setting)m.NEW_TIME=*seconds;
  r=_sendrec(CLOCK,&m);
  if(r!=OK || m.m_source!=CLOCK || m.m_type!=OK)return -5;
  if(!setting) {
    if((unsigned)m.NEW_TIME>0x7fffffffU)return -75;
    *seconds=(unsigned)m.NEW_TIME;
  }
  return 0;
}

#if !CP32_ROOT_RAM
CP32_IRAM_EXT static int cp32_shell_disk_write(unsigned offset,const char *p,int n)
{ return cp32_shell_disk_io(DEV_WRITE,offset,(char *)p,n); }
#if CP32_UPDATE_APPS
#include "app-update.h"
#include "app-payload.h"
CP32_IRAM_EXT __attribute__((noinline)) static void cp32_shell_update_apps(void)
{
  unsigned i,count=sizeof(cp32_update_entries)/sizeof(cp32_update_entries[0]);int r;
  cp32_shell_print("Updating /boot applications; keep power on.\r\n");
  for(i=0;i<=count;i++) {
    cp32_shell_print(i==count ? "/readme":cp32_update_entries[i].path);cp32_shell_flush();
    r=i==count ? cp32_update_readme(cp32_shell_disk_read,cp32_shell_disk_write,cp32_root_capacity()):
      cp32_update_one(cp32_shell_disk_read,cp32_shell_disk_write,
                      cp32_root_capacity(),&cp32_update_entries[i]);
    if(r<0) {
      char number[4];unsigned error=-r;
      number[0]='0'+error/10;number[1]='0'+error%10;number[2]=0;
      cp32_shell_print(" failed FS=");cp32_shell_print(number);
      cp32_shell_print("; stopped. Reboot before retry after IO error.\r\n");return;
    }
    cp32_shell_print(r==1 ? " unchanged\r\n":" installed\r\n");
  }
  cp32_shell_print("Apps update OK\r\n");
}
#endif
CP32_IRAM_EXT __attribute__((noinline)) static void cp32_shell_chmod(const char *args)
{
  char name[CP32_MINIX_PATH_MAX+1],path[CP32_MINIX_PATH_MAX+1];
  unsigned mode=0,digits=0,n=0;int r;
  while(*args==' ' || *args=='\t')args++;
  while(*args>='0' && *args<='7') {
    if(digits==4)goto usage;
    mode=mode*8+(unsigned)(*args++-'0');digits++;
  }
  if(!digits || (mode&~CP32_FS_ALL_MODES) || (*args!=' ' && *args!='\t'))goto usage;
  while(*args==' ' || *args=='\t')args++;
  while(*args && *args!=' ' && *args!='\t') {
    if(n==CP32_MINIX_PATH_MAX)goto usage;name[n++]=*args++;
  }
  name[n]=0;if(!n)goto usage;
  while(*args==' ' || *args=='\t')args++;
  if(*args)goto usage;
  r=cp32_minix_abspath(cp32_shell_cwd,name,path);
  if(!r)r=cp32_minix_chmod(cp32_shell_disk_read,cp32_shell_disk_write,
                          cp32_root_capacity(),path,mode);
  if(r<0) {
    cp32_shell_print("Chmod failed: ");cp32_shell_print_u32((uint32_t)-r);
    if(r==-CP32_SUPER_IO)cp32_shell_print(" (I/O failure; inspect after reboot)");
  } else cp32_shell_print("Mode updated");
  cp32_shell_print("\r\n");return;
usage:
  cp32_shell_print("Usage: chmod octal-mode path (rwx, setuid, setgid)\r\n");
}
CP32_IRAM_EXT static void cp32_shell_rename(const char *args)
{
  char name[CP32_MINIX_PATH_MAX+1],paths[2][CP32_MINIX_PATH_MAX+1];
  unsigned k,n,start;int r;
  for(k=0;k<2;k++) {
    n=start=0;
    while(*args==' ' || *args=='\t')args++;
    while(*args && *args!=' ' && *args!='\t') {
      if(n==CP32_MINIX_PATH_MAX)goto usage;
      if(*args=='/')start=n+1;name[n++]=*args++;
    }
    name[n]=0;
    if(n==start || (n-start==1 && name[start]=='.') ||
       (n-start==2 && name[start]=='.' && name[start+1]=='.'))goto usage;
    r=cp32_minix_abspath(cp32_shell_cwd,name,paths[k]);if(r)goto failure;
  }
  while(*args==' ' || *args=='\t')args++;
  if(*args)goto usage;
  r=cp32_fproc_move(&cp32_shell_state,&cp32_app_state,&cp32_shell_paths,cp32_shell_disk_read,cp32_shell_disk_write,
                      cp32_root_capacity(),paths[0],paths[1]);
failure:
  if(r<0) {
    cp32_shell_print("Rename failed: ");cp32_shell_print_u32((uint32_t)-r);
    if(r==-CP32_SUPER_IO)cp32_shell_print(" (I/O failure; inspect both names after reboot)");
  } else {cp32_shell_print("Rename OK");}
  cp32_shell_print("\r\n");return;
usage:
  cp32_shell_print("Usage: mv oldpath newpath (file or directory)\r\n");
}
CP32_IRAM_EXT __attribute__((noinline)) static void cp32_shell_copy(const char *args)
{
  char name[CP32_MINIX_PATH_MAX+1],paths[2][CP32_MINIX_PATH_MAX+1];
  unsigned k,n,start;int r;
  for(k=0;k<2;k++) {
    n=start=0;
    while(*args==' ' || *args=='\t')args++;
    while(*args && *args!=' ' && *args!='\t') {
      if(n==CP32_MINIX_PATH_MAX)goto usage;
      if(*args=='/')start=n+1;name[n++]=*args++;
    }
    name[n]=0;
    if(n==start || (n-start==1 && name[start]=='.') ||
       (n-start==2 && name[start]=='.' && name[start+1]=='.'))goto usage;
    r=cp32_minix_abspath(cp32_shell_cwd,name,paths[k]);if(r)goto failure;
  }
  while(*args==' ' || *args=='\t')args++;
  if(*args)goto usage;
  r=cp32_minix_copy(cp32_shell_disk_read,cp32_shell_disk_write,
                      cp32_root_capacity(),paths[0],paths[1]);
failure:
  if(r<0) {
    cp32_shell_print("Copy failed: ");cp32_shell_print_u32((uint32_t)-r);
    if(r==-CP32_SUPER_IO)cp32_shell_print(" (I/O failure; destination may be partial; inspect after reboot)");
  } else {cp32_shell_print("Copy OK");}
  cp32_shell_print("\r\n");return;
usage:
  cp32_shell_print("Usage: cp source destination (new regular file)\r\n");
}
CP32_IRAM_EXT __attribute__((noinline)) static void cp32_shell_mkdir(const char *args)
{
  char name[CP32_MINIX_PATH_MAX+1],path[CP32_MINIX_PATH_MAX+1];
  unsigned n=0,start=0;int r;
  while(*args==' ' || *args=='\t')args++;
  while(*args && *args!=' ' && *args!='\t') {
    if(n==CP32_MINIX_PATH_MAX)goto usage;
    if(*args=='/')start=n+1;name[n++]=*args++;
  }
  name[n]=0;
  while(*args==' ' || *args=='\t')args++;
  if(*args || n==start || (n-start==1 && name[start]=='.') ||
     (n-start==2 && name[start]=='.' && name[start+1]=='.'))goto usage;
  r=cp32_minix_abspath(cp32_shell_cwd,name,path);
  if(!r)r=cp32_minix_mkdir(cp32_shell_disk_read,cp32_shell_disk_write,
                           cp32_root_capacity(),path);
  if(r<0) {
    cp32_shell_print("Mkdir failed: ");cp32_shell_print_u32((uint32_t)-r);
    if(r==-CP32_SUPER_IO)cp32_shell_print(" (I/O failure; inspect after reboot)");
  } else {cp32_shell_print("Created directory ");cp32_shell_print(path);}
  cp32_shell_print("\r\n");return;
usage:
  cp32_shell_print("Usage: mkdir path (parent must exist)\r\n");
}
CP32_IRAM_EXT static void cp32_shell_remove(const char *args,int directory)
{
  char name[CP32_MINIX_PATH_MAX+1],path[CP32_MINIX_PATH_MAX+1];
  unsigned n=0,start=0;int r;
  while(*args==' ' || *args=='\t')args++;
  while(*args && *args!=' ' && *args!='\t') {
    if(n==CP32_MINIX_PATH_MAX)goto usage;
    if(*args=='/')start=n+1;name[n++]=*args++;
  }
  name[n]=0;
  while(*args==' ' || *args=='\t')args++;
  if(*args || n==start || (n-start==1 && name[start]=='.') ||
     (n-start==2 && name[start]=='.' && name[start+1]=='.'))goto usage;
  r=cp32_minix_abspath(cp32_shell_cwd,name,path);
  if(!r && directory) {
    struct cp32_minix_stat st;
    r=cp32_minix_stat(cp32_shell_disk_read,cp32_root_capacity(),path,&st);
    if(!r && cp32_fproc_dir_busy(st.inode,&cp32_shell_state,&cp32_app_state))r=-CP32_FILE_BUSY;
  }
  if(!r)r=directory ?
    cp32_minix_rmdir(cp32_shell_disk_read,cp32_shell_disk_write,
                     cp32_root_capacity(),path,cp32_shell_cwd):
    cp32_minix_unlink(cp32_shell_disk_read,cp32_shell_disk_write,
                     cp32_root_capacity(),path);
  if(r<0) {
    cp32_shell_print(directory ? "Rmdir failed: ":"Unlink failed: ");cp32_shell_print_u32((uint32_t)-r);
    if(r==-CP32_SUPER_IO)cp32_shell_print(" (I/O failure; inspect after reboot)");
  } else {cp32_shell_print("Removed ");cp32_shell_print(path);}
  cp32_shell_print("\r\n");return;
usage:
  cp32_shell_print(directory ? "Usage: rmdir path (empty directory)\r\n":
    "Usage: rm path (regular file; unlink path also accepted)\r\n");
}
CP32_IRAM_EXT static void cp32_shell_unlink(const char *args)
{ cp32_shell_remove(args,0); }
CP32_IRAM_EXT static void cp32_shell_rmdir(const char *args)
{ cp32_shell_remove(args,1); }
CP32_IRAM_EXT static void cp32_shell_link(const char *args)
{
  char source[CP32_MINIX_PATH_MAX+1],path[CP32_MINIX_PATH_MAX+1],name[CP32_MINIX_PATH_MAX+1],destination[CP32_MINIX_PATH_MAX+1];
  unsigned n=0,start=0;int r;
  while(*args==' ' || *args=='\t')args++;
  while(*args && *args!=' ' && *args!='\t') {
    if(n==CP32_MINIX_PATH_MAX)goto usage;source[n++]=*args++;
  }
  source[n]=0;if(!n)goto usage;
  while(*args==' ' || *args=='\t')args++;
  n=0;
  while(*args && *args!=' ' && *args!='\t') {
    if(n==CP32_MINIX_PATH_MAX)goto usage;
    if(*args=='/')start=n+1;name[n++]=*args++;
  }
  name[n]=0;if(n==start || n-start>14 ||
    (n-start==1 && name[start]=='.') ||
    (n-start==2 && name[start]=='.' && name[start+1]=='.'))goto usage;
  while(*args==' ' || *args=='\t')args++;
  if(*args)goto usage;
  r=cp32_minix_abspath(cp32_shell_cwd,source,path);
  if(!r)r=cp32_minix_abspath(cp32_shell_cwd,name,destination);
  if(!r)r=cp32_minix_link(cp32_shell_disk_read,cp32_shell_disk_write,
                              cp32_root_capacity(),path,destination);
  if(r<0) {
    cp32_shell_print("Link failed: ");cp32_shell_print_u32((uint32_t)-r);
    if(r==-CP32_SUPER_IO)cp32_shell_print(" (I/O failure; inspect after reboot)");
  } else {cp32_shell_print("Linked ");cp32_shell_print(destination);}
  cp32_shell_print("\r\n");return;
usage:
  cp32_shell_print("Usage: link existing newpath (parent must exist)\r\n");
}
CP32_IRAM_EXT __attribute__((noinline)) static void cp32_shell_truncate(const char *args)
{
  char name[CP32_MINIX_PATH_MAX+1],path[CP32_MINIX_PATH_MAX+1];
  unsigned n=0,length=0,digits=0;int r;
  while(*args==' ' || *args=='\t')args++;
  while(*args && *args!=' ' && *args!='\t') {
    if(n==CP32_MINIX_PATH_MAX)goto usage;name[n++]=*args++;
  }
  name[n]=0;if(!n)goto usage;
  while(*args==' ' || *args=='\t')args++;
  while(*args>='0' && *args<='9') {
    unsigned digit=(unsigned)(*args++-'0');
    if(length>(0x7fffffffU-digit)/10)goto usage;
    length=length*10+digit;digits++;
  }
  while(*args==' ' || *args=='\t')args++;
  if(!digits || *args)goto usage;
  r=cp32_minix_abspath(cp32_shell_cwd,name,path);
  if(!r)r=cp32_minix_truncate(cp32_shell_disk_read,cp32_shell_disk_write,
                             cp32_root_capacity(),path,length);
  if(r<0) {
    cp32_shell_print("Truncate failed: ");cp32_shell_print_u32((uint32_t)-r);
    if(r==-CP32_SUPER_IO)cp32_shell_print(" (I/O failure; inspect after reboot)");
  } else {
    cp32_shell_print("Truncated to ");cp32_shell_print_u32(length);
    cp32_shell_print(" bytes");
  }
  cp32_shell_print("\r\n");return;
usage:
  cp32_shell_print("Usage: truncate path length (shrink only)\r\n");
}
CP32_IRAM_EXT __attribute__((noinline)) static void cp32_shell_append(const char *args)
{
  char name[CP32_MINIX_PATH_MAX+1],path[CP32_MINIX_PATH_MAX+1];
  unsigned length=0,n;int r;
  while(*args==' ' || *args=='\t')args++;
  while(*args && *args!=' ' && *args!='\t') {
    if(length==CP32_MINIX_PATH_MAX)goto usage;
    name[length++]=*args++;
  }
  name[length]=0;if(!length || !*args)goto usage;args++;
  for(n=0;n<=64 && args[n];n++){}
  if(!n || n>64)goto usage;
  r=cp32_minix_abspath(cp32_shell_cwd,name,path);
  if(!r)r=cp32_minix_append(cp32_shell_disk_read,cp32_shell_disk_write,
                           cp32_root_capacity(),path,args,n);
  if(r<0) {
    cp32_shell_print("Append failed: ");cp32_shell_print_u32((uint32_t)-r);
    if(r==-CP32_SUPER_IO)cp32_shell_print(" (I/O failure; inspect after reboot)");
  } else {
    cp32_shell_print("Appended: ");cp32_shell_print_u32((uint32_t)r);
    cp32_shell_print(" bytes");
  }
  cp32_shell_print("\r\n");return;
usage:
  cp32_shell_print("Usage: append path text (1-64 bytes)\r\n");
}
CP32_IRAM_EXT __attribute__((noinline)) static void cp32_shell_create(const char *args)
{
  char name[CP32_MINIX_PATH_MAX+1],path[CP32_MINIX_PATH_MAX+1];
  unsigned length=0,start=0,n;int r;
  while(*args==' ' || *args=='\t')args++;
  while(*args && *args!=' ' && *args!='\t') {
    if(length==CP32_MINIX_PATH_MAX)goto usage;
    if(*args=='/')start=length+1;
    name[length++]=*args++;
  }
  name[length]=0;
  if(length==start || length-start>14 ||
     (length-start==1 && name[start]=='.') ||
     (length-start==2 && name[start]=='.' && name[start+1]=='.'))goto usage;
  if(*args)args++;
  for(n=0;n<=64 && args[n];n++){}
  if(n>64)goto usage;
  r=cp32_minix_abspath(cp32_shell_cwd,name,path);
  if(!r)r=cp32_minix_create(cp32_shell_disk_read,cp32_shell_disk_write,
                           cp32_root_capacity(),path,args,n);
  if(r<0) {
    cp32_shell_print("Create failed: ");cp32_shell_print_u32((uint32_t)-r);
    if(r==-CP32_SUPER_IO)cp32_shell_print(" (I/O failure; inspect after reboot)");
  } else {
    cp32_shell_print("Created ");cp32_shell_print(path);cp32_shell_print(": ");
    cp32_shell_print_u32((uint32_t)r);cp32_shell_print(" bytes");
  }
  cp32_shell_print("\r\n");return;
usage:
  cp32_shell_print("Usage: create path [text] (name <=14, text 0-64 bytes)\r\n");
}
CP32_IRAM_EXT __attribute__((noinline)) static void cp32_shell_patch(const char *args)
{
  char name[CP32_MINIX_PATH_MAX+1],path[CP32_MINIX_PATH_MAX+1];
  unsigned n=0,offset=0,digits=0;int r;
  while(*args==' ' || *args=='\t')args++;
  while(*args && *args!=' ' && *args!='\t') {
    if(n==CP32_MINIX_PATH_MAX)goto usage;name[n++]=*args++;
  }
  name[n]=0;if(!n)goto usage;
  while(*args==' ' || *args=='\t')args++;
  while(*args>='0' && *args<='9') {
    unsigned digit=(unsigned)(*args++-'0');
    if(offset>(0x7fffffffU-digit)/10)goto usage;
    offset=offset*10+digit;digits++;
  }
  if(!digits || (*args!=' ' && *args!='\t'))goto usage;
  args++; /* remaining text is literal, including additional spaces */
  for(n=0;args[n] && n<=64;n++){}
  if(!n || n>64)goto usage;
  r=cp32_minix_abspath(cp32_shell_cwd,name,path);
  if(!r)r=cp32_minix_patch(cp32_shell_disk_read,cp32_shell_disk_write,
                          cp32_root_capacity(),path,offset,args,n);
  if(r<0) {
    cp32_shell_print("Patch failed: ");cp32_shell_print_u32((uint32_t)-r);
    if(r==-CP32_SUPER_IO)cp32_shell_print(" (I/O failure; media may have changed)");
    cp32_shell_print("\r\n");
  } else {
    cp32_shell_print("Patch verified: ");cp32_shell_print_u32((uint32_t)r);
    cp32_shell_print(" bytes\r\n");
  }
  return;
usage:
  cp32_shell_print("Usage: patch path offset text (1-64 bytes, within file)\r\n");
}
#endif

CP32_IRAM_EXT __attribute__((noinline)) static void cp32_shell_df(void)
{
  struct cp32_minix_space info;int r;
  r=cp32_minix_space_read(cp32_shell_disk_read,cp32_root_capacity(),&info);
  if(r){cp32_shell_print("Space read failed: ");cp32_shell_print_u32((uint32_t)-r);}
  else {
    cp32_shell_print("Free KiB ");cp32_shell_print_u32(info.free_zones*(info.zone_size/1024));
    cp32_shell_print(" / ");cp32_shell_print_u32(info.zones*(info.zone_size/1024));
    cp32_shell_print("\r\nFree inodes ");cp32_shell_print_u32(info.free_inodes);
    cp32_shell_print(" / ");cp32_shell_print_u32(info.inodes);
  }
  cp32_shell_print("\r\n");
}
CP32_IRAM_EXT __attribute__((noinline)) static void cp32_shell_stat(const char *path)
{
  struct cp32_minix_stat info;
  char full[CP32_MINIX_PATH_MAX+1];
  int result = cp32_minix_abspath(cp32_shell_cwd,path,full);
  if (!result) result = cp32_minix_stat(cp32_shell_disk_read, cp32_root_capacity(), full, &info);
  if (result) {
    cp32_shell_print("Stat failed: ");
    cp32_shell_print_u32((unsigned)-result);
    cp32_shell_print("\r\n");
    return;
  }
  cp32_shell_print((info.mode & 0170000) == 0040000 ? "directory inode=" : "file inode=");
  cp32_shell_print_u32(info.inode);
  cp32_shell_print(" size="); cp32_shell_print_u32(info.size);
  cp32_shell_print(" links="); cp32_shell_print_u32(info.links);
  cp32_shell_print("\r\nuid="); cp32_shell_print_u32(info.uid);
  cp32_shell_print(" gid="); cp32_shell_print_u32(info.gid);
  cp32_shell_print(" atime="); cp32_shell_print_u32(info.atime);
  cp32_shell_print(" ctime="); cp32_shell_print_u32(info.ctime);
  cp32_shell_print(" mtime="); cp32_shell_print_u32(info.mtime);
  cp32_shell_print("\r\n");
}

CP32_IRAM_EXT __attribute__((noinline)) static void cp32_shell_fsinfo(void)
{
  struct cp32_minix_super super;
  int result = cp32_minix_super_read(cp32_shell_disk_read,
                                    cp32_root_capacity(), &super);
  switch (result) {
    case CP32_SUPER_OK:
      cp32_shell_print("MINIX V2 superblock: inodes=");
      cp32_shell_print_u32(super.ninodes);
      cp32_shell_print(" zones="); cp32_shell_print_u32(super.zones);
      cp32_shell_print("\r\nNot mounted\r\n");
      break;
    case CP32_SUPER_ABSENT: cp32_shell_print("No MINIX filesystem\r\n"); break;
    case CP32_SUPER_UNSUPPORTED: cp32_shell_print("Unsupported MINIX format\r\n"); break;
    case CP32_SUPER_INVALID: cp32_shell_print("Invalid MINIX geometry\r\n"); break;
    default: cp32_shell_print("Superblock read failed\r\n"); break;
  }
}

CP32_IRAM_EXT static void cp32_shell_ls(const char *path)
{
  struct cp32_dir dir=CP32_DIR_INIT;
  struct cp32_dirent entry;
  char full[CP32_MINIX_PATH_MAX+1];
  int result = cp32_minix_abspath(cp32_shell_cwd,path,full);
  if (!result) {
    result=cp32_opendir(cp32_shell_disk_read,cp32_root_capacity(),full,&dir);
  }
  if (result == 0) {
    while ((result = cp32_readdir(&dir, &entry)) > 0) {
      cp32_shell_print(entry.name);
      cp32_shell_print("\r\n");
    }
  }
  if(dir.fd>=0) {
    int closed=cp32_closedir(&dir);
    if(result>=0 && closed<0) result=closed;
  }
  if (result < 0) {
    cp32_shell_print("Directory read failed: ");
    cp32_shell_print_u32((unsigned)-result);
    cp32_shell_print("\r\n");
  }
}

CP32_IRAM_EXT static int cp32_shell_disk_check(void)
{
#if !CP32_ROOT_RAM
  /* Real media diagnostics are read-only; never overwrite a mounted volume. */
  struct cp32_minix_super super;
  cp32_cache_invalidate();
  return cp32_minix_super_read(cp32_shell_disk_read,cp32_root_capacity(),&super) ? EIO:OK;
#else
  static char saved[CP32_RAMDISK_SECTOR_SIZE], data[CP32_RAMDISK_SECTOR_SIZE];
  unsigned offset = cp32_root_capacity() - sizeof(saved), i;
  int result;
  result = cp32_shell_disk_io(DEV_READ, offset, saved, sizeof(saved));
  if (result != (int)sizeof(saved)) return result < 0 ? result : EIO;
  for (i = 0; i < sizeof(data); i++) data[i] = (char)(i ^ 0x5A);
  result = cp32_shell_disk_io(DEV_WRITE, offset, data, sizeof(data));
  if (result == (int)sizeof(data)) {
    memset(data, 0, sizeof(data));
    result = cp32_shell_disk_io(DEV_READ, offset, data, sizeof(data));
    if (result == (int)sizeof(data)) {
      result = OK;
      for (i = 0; i < sizeof(data); i++)
        if ((unsigned char)data[i] != (unsigned char)(i ^ 0x5A)) result = EIO;
    } else if (result >= 0) result = EIO;
  } else if (result >= 0) result = EIO;
  /* Restore even after a failed or partial test write/read. */
  if (cp32_shell_disk_io(DEV_WRITE, offset, saved, sizeof(saved)) != (int)sizeof(saved))
    return EIO;
  if (cp32_shell_disk_io(DEV_READ, offset, data, sizeof(data)) != (int)sizeof(data))
    return EIO;
  for (i = 0; i < sizeof(data); i++) if (saved[i] != data[i]) return EIO;
  return result;
#endif
}

/* MINIX commands/simple/tail.c count semantics, using seekable regular files.
 * Find the requested lines with bounded windows. Reads may stop
 * at zone boundaries, so fill each window before scanning it in reverse. */
CP32_IRAM_EXT static int cp32_shell_tail_scan(int fd,unsigned count,int bytes_mode,int from_start)
{
  char bytes[64];
  unsigned size, end, start, length, have, lines = 0, i;
  struct cp32_minix_stat info;
  int result=cp32_fd_fstat(fd,&info);
  if(result) return result;
  size=info.size;
  if(bytes_mode) {
    unsigned position=from_start ? (count ? count-1 : 0) : (count<size ? size-count : 0);
    if(position>size) position=size;
    return cp32_fd_seek(fd,position,0,0);
  }
  if(!from_start && !count) return cp32_fd_seek(fd,size,0,0);
  if(from_start) {
    unsigned remaining=count>0 ? count-1 : 0;
    result=cp32_fd_seek(fd,0,0,0);
    if(result || !remaining) return result;
    start=0;
    while((result=cp32_fd_read(fd,bytes,sizeof(bytes)))>0) {
      for(i=0;i<(unsigned)result;i++)
        if(bytes[i]=='\n' && --remaining==0)
          return cp32_fd_seek(fd,start+i+1,0,0);
      start+=(unsigned)result;
    }
    return result<0 ? result : cp32_fd_seek(fd,size,0,0);
  }
  end=size;
  while (end) {
    start = end > sizeof(bytes) ? end - sizeof(bytes) : 0;
    length = end - start;
    result = cp32_fd_seek(fd, start, 0, 0);
    if (result) return result;
    have = 0;
    while (have < length) {
      result = cp32_fd_read(fd, bytes + have, length - have);
      if (result <= 0) return result ? result : -CP32_SUPER_IO;
      have += result;
    }
    for (i = length; i > 0; i--) {
      unsigned position = start + i - 1;
      if (bytes[i-1] == '\n' && position != size - 1 && ++lines == count)
        return cp32_fd_seek(fd, position + 1, 0, 0);
    }
    end = start;
  }
  return cp32_fd_seek(fd, 0, 0, 0);
}

/* Scan through an owned duplicate; shared offset positions the original
 * descriptor for output, while closing this reference keeps it open. */
CP32_IRAM_EXT static int cp32_shell_tail_start(int fd,unsigned count,int bytes_mode,int from_start)
{
  int scan=cp32_fd_dup(fd), result;
  if(scan<0) return scan;
  result=cp32_shell_tail_scan(scan,count,bytes_mode,from_start);
  cp32_fd_close(scan);
  return result;
}

/* cat/head/tail/cmp retain their regular-file policy even though FS descriptors
 * now support read-only directories, as MINIX open does. */
CP32_IRAM_EXT static int cp32_shell_open_file(const char *path)
{
  struct cp32_minix_stat info;
  int fd=cp32_fd_open(cp32_shell_disk_read,cp32_root_capacity(),path);
  int result;
  if(fd<0) return fd;
  result=cp32_fd_fstat(fd,&info);
  if(!result && (info.mode & 0170000)==0040000) result=-CP32_FILE_IS_DIR;
  if(result) { cp32_fd_close(fd); return result; }
  return fd;
}

/* MINIX commands/simple/wc.c adapted to bounded descriptor reads.
 * Count raw bytes, LF lines and ASCII-whitespace-delimited words. Count word
 * starts, so EOF does not lose an unterminated word as in the old reference.
 * The single regular file has a 32-bit size, which bounds every counter. */
CP32_IRAM_EXT __attribute__((noinline)) static void cp32_shell_wc(const char *args)
{
  char full[CP32_MINIX_PATH_MAX+1], bytes[64];
  unsigned counts[3]={0,0,0}, flags=0, i;
  int fd=-1, result, word=0, printed=0;
  while(*args==' ' || *args=='\t') args++;
  if(args[0]=='-' && args[1]!='-') {
    args++;
    while(*args && *args!=' ' && *args!='\t') {
      if(*args=='l') flags|=1;
      else if(*args=='w') flags|=2;
      else if(*args=='c') flags|=4;
      else goto usage;
      args++;
    }
    if(!flags) goto usage;
    while(*args==' ' || *args=='\t') args++;
  }
  if(args[0]=='-' && args[1]=='-' && (args[2]==' ' || args[2]=='\t')) {
    args+=3;
    while(*args==' ' || *args=='\t') args++;
  } else if(args[0]=='-') goto usage;
  if(!*args) goto usage;
  if(!flags) flags=7;
  result=cp32_minix_abspath(cp32_shell_cwd,args,full);
  if(!result) {
    fd=cp32_shell_open_file(full);
    if(fd<0) result=fd;
  }
  if(!result) {
    while((result=cp32_fd_read(fd,bytes,sizeof(bytes)))>0) {
      counts[2]+=(unsigned)result;
      for(i=0;i<(unsigned)result;i++) {
        unsigned char c=(unsigned char)bytes[i];
        int space=c==' ' || (c>='\t' && c<='\r');
        if(c=='\n') counts[0]++;
        if(!space && !word) counts[1]++;
        word=!space;
      }
    }
  }
  if(fd>=0) cp32_fd_close(fd);
  if(result<0) {
    cp32_shell_print("Count failed: ");
    cp32_shell_print_u32((unsigned)-result);
    cp32_shell_print("\r\n");
    return;
  }
  /* Compact columns fit the LCD; always line, word, byte order. Never
   * publish partial counts if a read failed. */
  for(i=0;i<3;i++) if(flags & (1U<<i)) {
    if(printed) cp32_shell_print(" ");
    cp32_shell_print_u32(counts[i]); printed=1;
  }
  cp32_shell_print(" "); cp32_shell_print(args); cp32_shell_print("\r\n");
  return;
usage:
  cp32_shell_print("Usage: wc [-lwc] [--] filename\r\n");
}

CP32_IRAM_EXT int cp32_shell_app_read(void *context,uint32_t offset,
                                             unsigned char *buffer,unsigned count)
{
  int fd=*(int *)context;
  if(cp32_fd_seek(fd,offset,0,0)) return -1;
  unsigned done=0;
  while(done<count) {
    int n=cp32_fd_read(fd,(char *)buffer+done,count-done);
    if(n<=0 || (unsigned)n>count-done) return -1;
    done+=(unsigned)n;
  }
  return 0;
}
/* Nonblocking TTY poll for MM-owned interruptible reads. FS never waits for
 * a line on behalf of an application; the shell's own read remains blocking. */
CP32_IRAM_EXT int cp32_shell_app_poll(int fd,char *buffer,unsigned count)
{
  char input[64];message request;int result;
  int handle=cp32_fproc_handle(&cp32_app_state,fd);
  if(handle<=0 && handle!=CP32_TTY_INPUT)return -9;
  if(count>sizeof(input))return -22;
  if(!count && handle==CP32_TTY_INPUT)return 0;
  cp32_shell_flush();
  if(handle>0){
    result=cp32_fd_read(handle-1,input,count);
    if(result<0)return cp32_fs_errno(result);
  }
  else {
    memset(&request,0,sizeof(request));request.m_type=DEV_READ;
    request.TTY_LINE=0;request.PROC_NR=FS_PROC_NR;request.COUNT=count;
    request.ADDRESS=input;request.TTY_FLAGS=O_NONBLOCK;
    result=_sendrec(TTY_PROC_NR,&request);
    if(result!=OK || request.m_source!=TTY_PROC_NR || request.m_type!=TASK_REPLY ||
       request.REP_PROC_NR!=FS_PROC_NR)return -5;
    result=request.REP_STATUS;
    if(result==SUSPEND)return -5;
    if(result==-11 && !(cp32_fproc_flags(&cp32_app_state,fd,CP32_F_GETFL,0)&CP32_O_NONBLOCK))
      return CP32_READ_PENDING;
  }
  if(result>0 && (unsigned)result<=count)memcpy(buffer,input,result);
  return result>(int)count ? -5:result;
}

CP32_IRAM_EXT int cp32_shell_app_input(char *buffer,unsigned count)
{
  char input[64];
  int result;
  if(count>sizeof(input)) return -1;
  /* TTY copies into the FS caller's mapped stack, then FS copies into the
   * already validated application buffer while that child remains blocked. */
  cp32_shell_flush();
  int handle=cp32_fproc_handle(&cp32_app_state,0);
  if(handle<=0 && handle!=CP32_TTY_INPUT)return -9;
  result=handle>0 ? cp32_fd_read(handle-1,input,count):cp32_shell_tty_io(DEV_READ,input,count);
  if(result>0 && (unsigned)result<=count) memcpy(buffer,input,result);
  return result;
}

/* Clone only descriptors inherited from the shell. Its executable handle is private. */
#if defined(__XTENSA__)
#pragma GCC push_options
#pragma GCC optimize ("Os")
#endif
CP32_IRAM_EXT void cp32_shell_app_files_reset(void)
{ cp32_fproc_exit(&cp32_app_state); }
CP32_IRAM_EXT static int clone_shell_files(struct cp32_fproc *dst,unsigned pid)
{
  int saved=cp32_shell_state.fds[0],r;
  if(cp32_shell_input_fd>=0)cp32_shell_state.fds[0]=cp32_shell_input_fd+1;
  r=cp32_fproc_clone(dst,&cp32_shell_state,pid);
  cp32_shell_state.fds[0]=saved;
  return r;
}
CP32_IRAM_EXT int cp32_shell_app_files_start(unsigned pid)
{ return clone_shell_files(&cp32_app_state,pid); }
/* FS serializes registry changes with its file/cache operations. MM invokes
 * clone_launch only while FS is blocked in the initial launch handshake. */
CP32_IRAM_EXT int cp32_shell_clone_launch(struct cp32_fproc *dst,unsigned pid)
{
  int r=clone_shell_files(dst,pid);
  if(!r){dst->suspended=cp32_fproc_suspended;cp32_fproc_suspended=dst;}
  return r ? cp32_fs_errno(r):0;
}
CP32_IRAM_EXT int cp32_shell_clone_process(struct proc *parent,struct proc *child)
{
  struct cp32_fork_state *lifecycle=child->p_files->lifecycle;
  int r=cp32_fproc_clone(child->p_files,parent->p_files,(unsigned)child->p_pid);
  child->p_files->lifecycle=lifecycle;
  if(!r){child->p_files->suspended=cp32_fproc_suspended;cp32_fproc_suspended=child->p_files;}
  return r ? cp32_fs_errno(r):0;
}
CP32_IRAM_EXT void cp32_runtime_select_fs(struct proc *p)
{
  struct cp32_fproc *next=p->p_files,**link=&cp32_fproc_suspended;
  if(next==cp32_active_files)return;
  while(*link && *link!=next)link=&(*link)->suspended;
  if(!*link)panic("FS owner",NO_NUM);
  *link=next->suspended;
  if(cp32_active_files->pid) {
    cp32_active_files->suspended=cp32_fproc_suspended;
    cp32_fproc_suspended=cp32_active_files;
  }
  cp32_active_files=next;next->suspended=0;
}
CP32_IRAM_EXT void cp32_shell_drop_process(struct proc *p)
{
  struct cp32_fproc *files=p->p_files,**link=&cp32_fproc_suspended;
  if(files==cp32_active_files)cp32_active_files=&cp32_root_files;
  else {
    while(*link && *link!=files)link=&(*link)->suspended;
    if(!*link)panic("FS exit owner",NO_NUM);
    *link=files->suspended;
  }
  cp32_fproc_exit(files);files->suspended=0;
}
CP32_IRAM_EXT struct cp32_fproc *cp32_shell_app_files_current(void)
{ return cp32_active_files; }
/* MINIX FS do_fork clones once. Each process retains this address across
 * image switches; the suspended list indexes inactive namespace records. */
int cp32_shell_app_files_fork(struct cp32_fproc *child,unsigned pid)
{
  int r=cp32_fproc_clone(child,cp32_active_files,pid);
  if(r)return cp32_fs_errno(r);
  cp32_active_files->suspended=cp32_fproc_suspended;
  cp32_fproc_suspended=cp32_active_files;
  cp32_active_files=child;
  return 0;
}
void cp32_shell_app_files_exchange(struct cp32_fproc *other)
{
  struct cp32_fproc **link=&cp32_fproc_suspended;
  while(*link && *link!=other)link=&(*link)->suspended;
  if(!*link || !other->pid)panic("FS process owner",NO_NUM);
  *link=other->suspended;
  cp32_active_files->suspended=cp32_fproc_suspended;
  cp32_fproc_suspended=cp32_active_files;
  cp32_active_files=other;other->suspended=0;
}
void cp32_shell_app_files_restore(struct cp32_fproc *parent)
{
  struct cp32_fproc *child=cp32_active_files;
  cp32_shell_app_files_exchange(parent);
  cp32_fproc_suspended=child->suspended;
  cp32_fproc_exit(child);
}
CP32_IRAM_EXT void cp32_shell_app_files_exec(void)
{ cp32_fproc_exec(&cp32_app_state); }
CP32_IRAM_EXT int cp32_shell_app_files_owner(unsigned pid)
{ return pid && cp32_app_state.pid==pid; }
CP32_IRAM_EXT int cp32_shell_exec_open(const char *name,struct cp32_exec_file *file)
{ return cp32_fproc_exec_open(&cp32_app_state,cp32_shell_disk_read,cp32_root_capacity(),name,file); }
CP32_IRAM_EXT void cp32_shell_exec_close(int fd) {cp32_fd_close(fd);}

#if defined(__XTENSA__)
#pragma GCC pop_options
#endif

/* The selected application is pinned for this entire FS request. Only FS can
 * submit root-device operations. No queued mutation can run before reset. */
CP32_IRAM_EXT int cp32_shell_reboot(int mode,const void *buffer,unsigned count)
{
  int result;
  if(cp32_app_state.euid)return -1;
  if(mode!=CP32_RBT_REBOOT || buffer || count)return -22;
  result=cp32_shell_disk_io(CP32_DEV_SYNC,0,0,0);
  if(result!=OK)return result<0 ? result:-5;
  /* Linked files have no dirty write-back state. Last-close reclamation of
   * open, unlinked inodes is the only persistent application exit work. */
  result=cp32_fd_shutdown();
  if(result<0)return cp32_fs_errno(result);
  if(result) {
    result=cp32_shell_disk_io(CP32_DEV_SYNC,0,0,0);
    if(result!=OK)return result<0 ? result:-5;
  }
  cp32_hardware_reset();
  return -5;
}

/* Both records are nine 32-bit unsigned fields in the same declared order. */
typedef char cp32_stat_layout_check[(sizeof(struct cp32_app_stat)==
                                    sizeof(struct cp32_minix_stat)) ? 1 : -1];
CP32_IRAM_EXT int cp32_shell_app_file(unsigned op,int fd,void *buffer,unsigned arg)
{
#if CP32_ROOT_RAM
  cp32_disk_writer write=0;
#else
  cp32_disk_writer write=cp32_shell_disk_write;
#endif
  /* The SD backend locks further writes after a verification failure. */
  if((op==CP32_APP_ACCESS || op==CP32_APP_OPEN_MODE || op==CP32_APP_CHMOD ||
      op==CP32_APP_FCHMOD || op==CP32_APP_CHOWN || op==CP32_APP_UTIME) && !cp32_root_writable())write=0;
  if(op==CP32_APP_TIME || op==CP32_APP_STIME) {
    if(op==CP32_APP_STIME && cp32_app_state.euid)return -1;
    return cp32_shell_clock(op==CP32_APP_STIME,buffer);
  }
  if(op==CP32_APP_UTIME) {
    struct cp32_app_utime_request *q=buffer;unsigned now;int r=cp32_shell_clock(0,&now);
    return r ? r:cp32_fproc_utime(&cp32_app_state,cp32_shell_disk_read,write,
      cp32_root_capacity(),q->path,q->atime,q->mtime,now,q->current);
  }
  if(op==CP32_APP_SYNC || op==CP32_APP_FSYNC) {
    int r=cp32_fproc_file(&cp32_app_state,cp32_shell_disk_read,write,
                          cp32_root_capacity(),op,fd,buffer,arg);
    if(r)return r;
    return cp32_shell_disk_io(CP32_DEV_SYNC,0,0,0)==OK ? 0:-5;
  }
  if(cp32_fproc_namespace_op(op))
    return cp32_fproc_namespace(&cp32_app_state,&cp32_shell_state,&cp32_shell_paths,
      cp32_shell_disk_read,cp32_root_writable() ? write:0,cp32_root_capacity(),op,buffer);
  return cp32_fproc_file(&cp32_app_state,cp32_shell_disk_read,write,
                          cp32_root_capacity(),op,fd,buffer,arg);
}

CP32_IRAM_EXT static void cp32_shell_app_output(const char *buffer,unsigned count)
{
  char text[65];
  unsigned n=0,i;
  for(i=0;i<count;i++) {
    unsigned char c=buffer[i];
    if(n>61) { text[n]=0; cp32_shell_print(text); n=0; }
    if(c=='\n') text[n++]='\r';
    text[n++]=(c=='\n' || (c>=32 && c<=126)) ? c : '?';
  }
  text[n]=0; cp32_shell_print(text);
}
/* Application words are bounded by the 63-byte shell input line. */
/* Bounded in-place word decoding, a subset of MINIX ash's quote removal.
 * No expansion, operators or multiline continuation in this bootstrap shell.
 * Output never grows; callers discard all words on a syntax/limit error. */
CP32_IRAM_EXT static int cp32_shell_words(char *text,const char **argv,
                                         unsigned capacity,unsigned *count)
{
  char *read=text,*write=text;
  unsigned n=0;
  while(*read) {
    char quote=0;
    while(*read==' ' || *read=='\t') read++;
    if(!*read) break;
    if(n==capacity) return -1;
    argv[n++]=write;
    while(*read && (quote || (*read!=' ' && *read!='\t'))) {
      char c=*read++;
      if(c==quote) { quote=0; continue; }
      if(!quote && (c=='\'' || c=='"')) { quote=c; continue; }
      if(c=='\\' && quote!='\'') {
        if(!*read) return -2;
        if(quote=='"' && *read!='"' && *read!='\\' &&
           *read!='$' && *read!='`') { *write++=c; continue; }
        c=*read++;
      }
      *write++=c;
    }
    if(quote) return -2;
    /* Advance before writing NUL when read and write still coincide. */
    while(*read==' ' || *read=='\t') read++;
    *write++=0;
  }
  *count=n;
  return 0;
}

/* One trailing input redirection; quoted/escaped '<' stays an argument. */
CP32_IRAM_EXT static int cp32_shell_redirect(char *text,const char **path)
{
  char *p=text,*split=0,quote=0;
  unsigned count;
  *path=0;
  for(;*p;p++) {
    if(*p=='\\' && quote!='\'' && p[1]) {
      if(!quote || p[1]=='"' || p[1]=='\\' || p[1]=='$' || p[1]=='`') p++;
      continue;
    }
    if(quote) {if(*p==quote)quote=0;continue;}
    if(*p=='\'' || *p=='"') {quote=*p;continue;}
    if(*p=='<') {if(split)return -1;split=p;}
  }
  if(!split) return 0;
  *split++=0;
  if(cp32_shell_words(split,path,1,&count) || count!=1 || !(*path)[0]) return -1;
  return 0;
}

CP32_IRAM_EXT static void cp32_shell_ps(void);
CP32_IRAM_EXT static int cp32_shell_mm_exchange(void);
CP32_IRAM_EXT __attribute__((noinline)) static void cp32_shell_test_progress(char *text,int count)
{
  if(cp32_shell_tty_io(DEV_WRITE,text,count)!=count)panic("test display",NO_NUM);
}
/* Removable acceptance runner. Start each case as a fresh foreground job
 * and drain its adopted descendants before checking the next case. */
CP32_IRAM_EXT static int cp32_shell_app_tests(int *fd,const struct cp32_exec_file *file)
{
  static const char *const cases[]={"--process","--signals","--orphan","--io-exec"};
  const char *argv[]={"hello",0};unsigned i;int result,status;
  cp32_shell_test_progress("\r\n",2);
  for(i=0;i<sizeof(cases)/sizeof(cases[0]);i++) {
    argv[1]=cases[i];cp32_shell_print("[TEST ");cp32_shell_print(cases[i]);cp32_shell_print("]\r\n");
    status=0;
    result=cp32_application_run(cp32_shell_app_read,fd,file,2,argv,cp32_shell_app_output,&status);
    if(result || status) {
      cp32_shell_print("[TEST FAIL]\r\n");
      return result ? -1:status;
    }
    cp32_shell_test_progress(".",1);
  }
  cp32_shell_ps();
  cp32_shell_print("[TEST mm]\r\n");
  if(cp32_shell_mm_exchange()) {cp32_shell_print("[TEST FAIL]\r\n");return 202;}
  cp32_shell_test_progress(".",1);
  cp32_shell_print("[TEST ALL PASS]\r\n");return 0;
}

CP32_IRAM_EXT static void cp32_shell_launch(const char *args,int mode)
{
  struct cp32_exec_file file;
  char copy[64], full[CP32_MINIX_PATH_MAX+1], *p;
  const char *argv[9],*input_path;
  int hello=mode==1;
  unsigned argc=hello ? 1 : 0,n=0;
  int status=0,result,fd,suite;
  if(hello) argv[0]="hello";
  while(n<sizeof(copy)-1 && args[n]) { copy[n]=args[n]; n++; }
  if(args[n]) goto usage;
  copy[n]=0;
  if(cp32_shell_redirect(copy,&input_path)) {
    cp32_shell_print("Invalid input redirection\r\n");return;
  }
  result=cp32_shell_words(copy,argv+argc,9-argc,&n);
  if(result==-2) { cp32_shell_print("Invalid command quoting\r\n"); return; }
  if(result) goto usage;
  argc+=n;
  if(!argc || !argv[0][0]) goto usage;
  /* MINIX shell lookup: slash bypasses PATH; builtins were handled first.
   * The bootstrap environment currently has the single fixed PATH=/boot. */
  p=(char *)argv[0];
  while(*p && *p!='/') p++;
  result=cp32_minix_abspath(mode==2 && !*p ? "/boot" : cp32_shell_cwd,
                           hello ? "/boot/hello" : argv[0],full);
  if(result) { cp32_shell_print("Invalid executable path\r\n"); return; }
  suite=argc==2 && !strcmp(argv[1],"--t") && !strcmp(full,"/boot/hello");
  if(suite && input_path) {cp32_shell_print("[TEST no redirection]\r\n");return;}
  fd=cp32_fproc_exec_open(&cp32_shell_state,cp32_shell_disk_read,cp32_root_capacity(),full,&file);
  if(fd<0) {
    if(fd==-13)cp32_shell_print("File is not executable\r\n");
    else cp32_shell_print(mode==2 ? "Command not found\r\n" : "Cannot open executable\r\n");
    return;
  }
  if(!result && input_path) {
    result=cp32_minix_abspath(cp32_shell_cwd,input_path,full);
    if(!result) cp32_shell_input_fd=cp32_shell_open_file(full);
    if(result || cp32_shell_input_fd<0) {
      cp32_fd_close(fd);cp32_shell_print("Cannot open input\r\n");return;
    }
  }
  if(suite){cp32_shell_flush();cp32_shell_usb_only=1;}
  if(!result) result=cp32_application_run(cp32_shell_app_read,&fd,&file,
                                        argc,argv,cp32_shell_app_output,&status);
  if(!result && suite) {
    if(status==CP32_HELLO_TEST_REQUEST) {
      status=cp32_shell_app_tests(&fd,&file);
      if(status<0)result=-1;
    } else {cp32_shell_print("[TEST unavailable: update hello]\r\n");status=201;}
  }
  if(cp32_shell_input_fd>=0) {cp32_fd_close(cp32_shell_input_fd);cp32_shell_input_fd=-1;}
  cp32_fd_close(fd);
  if(result) cp32_shell_print(hello ? "Hello load failed\r\n" : "Application load failed\r\n");
  else {
    cp32_shell_print(hello ? "Hello exit=" : "Application exit=");
    if(status<0) { cp32_shell_print("-"); cp32_shell_print_u32(0U-(unsigned)status); }
    else cp32_shell_print_u32((unsigned)status);
    cp32_shell_print("\r\n");
  }
  if(suite) {
    cp32_shell_usb_only=0;
    cp32_shell_display("\r\n");
    cp32_shell_display(!result && !status ? "[TEST ALL PASS]\r\n":"[TEST FAIL]\r\n");
  }
  return;
usage:
  cp32_shell_print(hello ? "Usage: hello [up to 8 arguments]\r\n" :
                          "Usage: run path [up to 8 arguments]\r\n");
}

CP32_IRAM_EXT static void cp32_shell_hello(const char *args)
{
  cp32_shell_launch(args,1);
}

/* mode: 0=whole file, 1=tail, 2=head (positive line count). */
CP32_IRAM_EXT static void cp32_shell_show(const char *name,int mode,unsigned count,int bytes_mode,int from_start)
{
  int fd=-1;
  char bytes[64], text[129];
  unsigned i, n, printed = 0;
  int result, newline = 1;
  char full[CP32_MINIX_PATH_MAX+1];
  result = cp32_minix_abspath(cp32_shell_cwd,name,full);
  if (!result) {
    fd=cp32_shell_open_file(full);
    if(fd<0) result=fd;
  }
  if (!result && mode==1) result = cp32_shell_tail_start(fd,count,bytes_mode,from_start);
  if (!result) {
    while ((result = cp32_fd_read(fd, bytes, sizeof(bytes))) > 0) {
      n = 0;
      for (i = 0; i < (unsigned)result; i++) {
        unsigned char ch = (unsigned char)bytes[i];
        if (ch == '\n') { text[n++] = '\r'; text[n++] = '\n'; }
        else text[n++] = (ch >= 0x20 && ch <= 0x7e) ? ch : '?';
        newline = ch == '\n';
        if(mode==2 && newline && --count==0) break;
      }
      text[n] = 0;
      cp32_shell_print(text);
      printed = 1;
      if(mode==2 && !count) { result=0; break; }
    }
  }
  if(fd>=0) cp32_fd_close(fd);
  if (printed && !newline) cp32_shell_print("\r\n");
  if (result < 0) {
    if (result == -CP32_FILE_NOT_FOUND) cp32_shell_print("File not found\r\n");
    else if (result == -CP32_FILE_IS_DIR) cp32_shell_print("Is a directory\r\n");
    else if (result == -CP32_FILE_NAME) cp32_shell_print("Invalid path\r\n");
    else if (result == -CP32_FILE_NOT_DIR) cp32_shell_print("Not a directory\r\n");
    else {
      cp32_shell_print("File read failed: ");
      cp32_shell_print_u32((unsigned)-result);
      cp32_shell_print("\r\n");
    }
  }
}

CP32_IRAM_EXT static void cp32_shell_cat(const char *name)
{
  cp32_shell_show(name,0,0,0,0);
}

/* MINIX commands/simple/head.c: default ten lines and historical -N.
 * Also accept -n N; retain positive counts and a single regular file.
 * No stdio or heap is needed on the freestanding Xtensa target. */
CP32_IRAM_EXT static void cp32_shell_head(const char *args)
{
  unsigned count=10;
  char *end;
  long number;
  while(*args==' ' || *args=='\t') args++;
  if(args[0]=='-' && args[1]!='-') {
    args++;
    if(args[0]=='n' && (args[1]==' ' || args[1]=='\t')) {
      args++;
      while(*args==' ' || *args=='\t') args++;
    }
    if(*args<'0' || *args>'9') goto usage;
    errno=0;
    number=strtol(args,&end,10);
    if(errno || number<=0 || (*end!=' ' && *end!='\t')) goto usage;
    count=(unsigned)number;
    args=end;
    while(*args==' ' || *args=='\t') args++;
  }
  if(args[0]=='-' && args[1]=='-' && (args[2]==' ' || args[2]=='\t')) {
    args+=3;
    while(*args==' ' || *args=='\t') args++;
  } else if(args[0]=='-') goto usage;
  if(!*args) goto usage;
  cp32_shell_show(args,2,count,0,0);
  return;
usage:
  cp32_shell_print("Usage: head [-N | -n N] [--] filename\r\n");
}

CP32_IRAM_EXT static void cp32_shell_tail(const char *args)
{
  unsigned count=10;
  int bytes_mode=0,from_start=0;
  char *end;
  long number;
  while(*args==' ' || *args=='\t') args++;
  if(args[0]=='-' && (args[1]=='n' || args[1]=='c') &&
      (args[2]==' ' || args[2]=='\t')) {
    bytes_mode=args[1]=='c';
    args+=3;
    while(*args==' ' || *args=='\t') args++;
    from_start=*args=='+';
    errno=0;
    number=strtol(args,&end,10);
    if(errno || end==args || (*end!=' ' && *end!='\t')) goto usage;
    count=number<0 ? (unsigned)(-(number+1))+1U : (unsigned)number;
    args=end;
    while(*args==' ' || *args=='\t') args++;
  }
  if(args[0]=='-' && args[1]=='-' && (args[2]==' ' || args[2]=='\t')) {
    args+=3;
    while(*args==' ' || *args=='\t') args++;
  } else if(args[0]=='-') goto usage;
  if(!*args) goto usage;
  cp32_shell_show(args,1,count,bytes_mode,from_start);
  return;
usage:
  cp32_shell_print("Usage: tail [-n count | -c count] [--] filename\r\n");
}

/* Allocate/release via MM's real IPC service; never touch allocator state
 * from the client. The temporary allocation is released on every success. */
CP32_IRAM_EXT static int cp32_shell_mm_exchange(void)
{
  message m;
  int result;
  memset(&m, 0, sizeof(m));
  m.m_type = CP32_MM_ALLOCATE;
  m.m1_i1 = 1;
  result = _sendrec(MM_PROC_NR, &m);
  if (result != OK) return result;
  if (m.m_source != MM_PROC_NR) return EIO;
  if (m.m_type != OK) return m.m_type;
  if (m.m1_i1 <= 0) return EIO;
  m.m_type = CP32_MM_RELEASE;
  result = _sendrec(MM_PROC_NR, &m);
  if (result != OK) return result;
  if (m.m_source != MM_PROC_NR) return EIO;
  return m.m_type;
}

/* Read-only MINIX SYS queries through the production system-task loop. */
CP32_IRAM_EXT static int cp32_shell_sys_query(uint32_t *ticks)
{
  message request;
  int result;
  memset(&request, 0, sizeof(request));
  request.m_type = SYS_GETSP;
  request.PROC1 = FS_PROC_NR;
  result = _sendrec(SYSTASK, &request);
  if (result != OK) return result;
  if (request.m_source != SYSTASK) return EIO;
  if (request.m_type != OK) return request.m_type;
  if (request.STACK_PTR == (char *)0 || ((uintptr_t)request.STACK_PTR & 15))
    return EIO;
  memset(&request, 0, sizeof(request));
  request.m_type = SYS_TIMES;
  request.PROC1 = FS_PROC_NR;
  result = _sendrec(SYSTASK, &request);
  if (result != OK) return result;
  if (request.m_source != SYSTASK) return EIO;
  if (request.m_type != OK) return request.m_type;
  *ticks = (uint32_t)request.BOOT_TICKS;
  return OK;
}

/* Previous-directory policy belongs to the command client, not FS chdir. */
CP32_IRAM_EXT __attribute__((noinline)) static void cp32_shell_cd(const char *path)
{
  char next[CP32_MINIX_PATH_MAX+1];
  int previous = strcmp(path, "-") == 0;
  int result;
  if (previous && !cp32_shell_previous[0]) {
    cp32_shell_print("No previous directory\r\n");
    return;
  }
  strcpy(next, cp32_shell_cwd);
  result = cp32_minix_chdir(cp32_shell_disk_read, cp32_root_capacity(),
                           next, previous ? cp32_shell_previous : path);
  if(!result)result=cp32_fproc_chdir(&cp32_shell_state,cp32_shell_disk_read,cp32_root_capacity(),next);
  if (result) {
    cp32_shell_print("Directory change failed: ");
    cp32_shell_print_u32((unsigned)-result); cp32_shell_print("\r\n");
    return;
  }
  strcpy(cp32_shell_previous, cp32_shell_cwd);
  strcpy(cp32_shell_cwd, next);
  if (previous) {
    cp32_shell_print(cp32_shell_cwd); cp32_shell_print("\r\n");
  }
}

/* Compare raw bytes through two independent opens. No quoting/escape syntax
 * yet: the command client accepts two whitespace-separated path arguments. */
CP32_IRAM_EXT __attribute__((noinline)) static void cp32_shell_cmp(const char *args)
{
  char names[2][64], full[CP32_MINIX_PATH_MAX+1], bytes[2][64];
  int fd[2]={-1,-1}, result=0, a, b;
  unsigned i, j;
  for(i=0;i<2;i++) {
    while(*args==' ' || *args=='\t') args++;
    j=0;
    while(*args && *args!=' ' && *args!='\t') {
      if(j==63) goto usage;
      names[i][j++]=*args++;
    }
    names[i][j]=0;
    if(!j) goto usage;
  }
  while(*args==' ' || *args=='\t') args++;
  if(*args) goto usage;
  for(i=0;i<2;i++) {
    result=cp32_minix_abspath(cp32_shell_cwd,names[i],full);
    if(result) goto done;
    fd[i]=cp32_shell_open_file(full);
    if(fd[i]<0) { result=fd[i]; goto done; }
  }
  for(;;) {
    a=cp32_fd_read(fd[0],bytes[0],64);
    if(a<0) { result=a; break; }
    b=cp32_fd_read(fd[1],bytes[1],64);
    if(b<0) { result=b; break; }
    if(a!=b) { result=1; break; }
    for(j=0;j<(unsigned)a;j++) if(bytes[0][j]!=bytes[1][j]) break;
    if(j!=(unsigned)a) { result=1; break; }
    if(!a) break;
  }
done:
  for(i=0;i<2;i++) if(fd[i]>=0) cp32_fd_close(fd[i]);
  if(result<0) {
    cp32_shell_print("Compare failed: "); cp32_shell_print_u32((unsigned)-result);
    cp32_shell_print("\r\n");
  } else cp32_shell_print(result ? "Files differ\r\n" : "Files identical\r\n");
  return;
usage:
  cp32_shell_print("Usage: cmp file1 file2\r\n");
}

CP32_IRAM_EXT __attribute__((noinline)) static void cp32_shell_ticks(const char *prefix,unsigned user,unsigned system)
{
  cp32_shell_print(prefix);cp32_shell_print_u32(user);
  cp32_shell_print("/");cp32_shell_print_u32(system);
}

/* One small snapshot on the stack; output can block after the lock is released. */
CP32_IRAM_EXT __attribute__((noinline)) static void cp32_shell_ps(void)
{
  struct cp32_proc_info p;int n;const char *state;
  cp32_shell_print("EP PID ST U/S NAME\r\n");
  for(n=-NR_TASKS;n<NR_PROCS;n++) {
    if(cp32_proc_info(n,&p)!=1)continue;
    state=p.flags&P_ZOMBIE ? "ZOM":p.flags&NO_MAP ? "MAP":p.flags&P_STOP ? "STP":
      (p.flags&(SENDING|RECEIVING))==(SENDING|RECEIVING) ? "SR":
      p.flags&SENDING ? "SND":p.flags&RECEIVING ? "RCV":
      p.flags ? "BLK":p.running ? "RUN":"RDY";
    if(n<0)cp32_shell_print("-");
    cp32_shell_print_u32(n<0 ? (unsigned)-n:(unsigned)n);
    cp32_shell_print(" ");cp32_shell_print_u32((unsigned)p.pid);
    cp32_shell_print(" ");cp32_shell_print(state);
    cp32_shell_ticks(" ",p.user_ticks,p.system_ticks);
    cp32_shell_print(" ");cp32_shell_print(p.name);cp32_shell_print("\r\n");
    if(p.child_user_ticks || p.child_system_ticks) {
      cp32_shell_ticks(" children ",p.child_user_ticks,p.child_system_ticks);
      cp32_shell_print("\r\n");
    }
  }
}

CP32_IRAM_EXT __attribute__((noinline)) static void cp32_shell_date(const char *args)
{
  unsigned value=0,digit;int setting=*args!=0,r;
  if(setting) {
    while(*args) {
      digit=(unsigned char)*args++-'0';
      if(digit>9 || value>(0x7fffffffU-digit)/10) {cp32_shell_print("Usage: date [seconds]\r\n");return;}
      value=value*10+digit;
    }
  }
  r=cp32_shell_clock(setting,&value);
  if(r)cp32_shell_print("Clock failed\r\n");
  else {cp32_shell_print_u32(value);cp32_shell_print("\r\n");}
}
CP32_IRAM_EXT __attribute__((noinline)) static void cp32_shell_touch(const char *name)
{
  unsigned now;int r;char path[256];
#if CP32_ROOT_RAM
  cp32_disk_writer writer=0;
#else
  cp32_disk_writer writer=cp32_shell_disk_write;
#endif
  r=cp32_shell_clock(0,&now);
  if(!r)r=cp32_fproc_utime(&cp32_shell_state,cp32_shell_disk_read,writer,
                           cp32_root_capacity(),name,0,0,now,1);
#if !CP32_ROOT_RAM
  if(r==-2 && *name) {
    r=cp32_minix_abspath(cp32_shell_cwd,name,path);
    if(!r)r=cp32_minix_create(cp32_shell_disk_read,writer,cp32_root_capacity(),path,0,0);
    if(!r)r=cp32_fproc_utime(&cp32_shell_state,cp32_shell_disk_read,writer,
                             cp32_root_capacity(),name,0,0,now,1);
  }
#else
  (void)path;
#endif
  cp32_shell_print(r ? "Touch failed\r\n":"Touch OK\r\n");
}

#if !CP32_ROOT_RAM
CP32_IRAM_EXT static int cp32_shell_time_now(unsigned *now)
{ return cp32_shell_clock(0,now); }
#endif
/* Keep command-local buffers out of the persistent shell/exec call chain.
 * FS has a 4 KiB stack directly above the suspended MM server stack. */
CP32_IRAM_EXT static void cp32_shell_command(const char *line)
{
#if !CP32_ROOT_RAM
  cp32_fs_time_bind(cp32_shell_disk_read,cp32_shell_disk_write,cp32_shell_time_now);
#endif
  if(!strcmp(line,"ps")) {
    cp32_shell_ps();
  } else if(!strcmp(line,"date") || (line[0]=='d' && line[1]=='a' && line[2]=='t' && line[3]=='e' && line[4]==' ')) {
    cp32_shell_date(line[4] ? line+5:"");
  } else if((line[0]=='t' && line[1]=='o' && line[2]=='u' && line[3]=='c' && line[4]=='h' && line[5]==' ')) {
    cp32_shell_touch(line+6);
  } else if (strcmp(line,"sync")==0) {
    cp32_shell_print(cp32_shell_disk_io(CP32_DEV_SYNC,0,0,0)==OK ?
                     "Sync OK\r\n":"Sync failed\r\n");
  } else if (strcmp(line, "ipc") == 0) {
    message request;
    struct termios attributes;
    int result;
    memset(&request, 0, sizeof(request));
    memset(&attributes, 0, sizeof(attributes));
    request.m_type = DEV_IOCTL;
    request.TTY_LINE = 0;
    request.PROC_NR = FS_PROC_NR;
    request.TTY_REQUEST = TCGETS;
    request.ADDRESS = (char *)&attributes;
    result = _sendrec(TTY_PROC_NR, &request);
    if (result == OK && (request.m_source != TTY_PROC_NR ||
        request.m_type != TASK_REPLY || request.REP_PROC_NR != FS_PROC_NR))
      result = EIO;
    if (result == OK) result = request.REP_STATUS;
    cp32_shell_print("[TTY IPC V44 reply-result=");
    cp32_shell_print_u32((uint32_t)result);
    cp32_shell_print("]\r\n");
  } else if (strcmp(line, "mm") == 0) {
    int result = cp32_shell_mm_exchange();
    int saved_ps = lock_save();
    usbj_print("[MM IPC V44 alloc-release-result=");
    usbj_print_u32((uint32_t)result);
    usbj_print("]\r\n");
    restore_lock(saved_ps);
    cp32_shell_display(result == OK ? "MM alloc/release OK\r\n" :
                                           "MM alloc/release failed\r\n");
  } else if (strcmp(line, "sys") == 0) {
    uint32_t ticks = 0;
    int result = cp32_shell_sys_query(&ticks);
    int saved_ps = lock_save();
    usbj_print("[SYS IPC V44 result="); usbj_print_u32((uint32_t)result);
    usbj_print(" uptime="); usbj_print_u32(ticks);
    usbj_print("]\r\n");
    restore_lock(saved_ps);
    cp32_shell_display(result == OK ? "SYS queries OK\r\n" :
                                           "SYS queries failed\r\n");
  } else if (strcmp(line, "write") == 0) {
    char text[] = "TTY write via IPC\n";
    int result, saved_ps;
    result = cp32_shell_tty_io(DEV_WRITE, text, sizeof(text) - 1);
    saved_ps = lock_save();
    usbj_print("[TTY WRITE V44 result="); usbj_print_u32((uint32_t)result);
    usbj_print(" expected="); usbj_print_u32(sizeof(text) - 1);
    usbj_print("]\r\n");
    restore_lock(saved_ps);
  } else if (strcmp(line, "hello") == 0 ||
             (line[0]=='h' && line[1]=='e' && line[2]=='l' && line[3]=='l' && line[4]=='o' && (line[5]==' ' || line[5]=='\t'))) {
    cp32_shell_hello(line[5] ? line+6 : "");
  } else if (strcmp(line,"run")==0 ||
             (line[0]=='r' && line[1]=='u' && line[2]=='n' &&
              (line[3]==' ' || line[3]=='\t'))) {
    cp32_shell_launch(line[3] ? line+4 : "",0);
  } else if (strcmp(line, "font") == 0) {
    cp32_shell_print("< > [ ] { } ( ) | ? \" ' \\ ! + - _ / = . .. A a C c\r\n");
  } else if (strcmp(line, "ls") == 0) {
    cp32_shell_ls(".");
  } else if (line[0] == 'l' && line[1] == 's' && line[2] == ' ') {
    cp32_shell_ls(line + 3);
  } else if (line[0] == 'c' && line[1] == 'a' && line[2] == 't' && line[3] == ' ') {
    cp32_shell_cat(line + 4);
  } else if (strcmp(line, "cat") == 0) {
    cp32_shell_print("Usage: cat filename\r\n");
  } else if (line[0] == 't' && line[1] == 'a' && line[2] == 'i' &&
             line[3] == 'l' && line[4] == ' ') {
    cp32_shell_tail(line + 5);
  } else if (line[0]=='h' && line[1]=='e' && line[2]=='a' &&
             line[3]=='d' && (line[4]==' ' || line[4]=='\t')) {
    cp32_shell_head(line+5);
  } else if (strcmp(line, "wc") == 0 ||
             (line[0]=='w' && line[1]=='c' && (line[2]==' ' || line[2]=='\t'))) {
    cp32_shell_wc(line[2] ? line+3 : "");
  } else if (strcmp(line, "head") == 0) {
    cp32_shell_head("");
  } else if (strcmp(line, "tail") == 0) {
    cp32_shell_tail("");
  } else if (line[0] == 's' && line[1] == 't' && line[2] == 'a' &&
             line[3] == 't' && line[4] == ' ') {
    cp32_shell_stat(line + 5);
  } else if (strcmp(line, "stat") == 0) {
    cp32_shell_print("Usage: stat pathname\r\n");
  } else if (strcmp(line, "pwd") == 0) {
    cp32_shell_print(cp32_shell_cwd); cp32_shell_print("\r\n");
  } else if (strcmp(line, "cd") == 0 ||
             (line[0]=='c' && line[1]=='d' && line[2]==' ')) {
    cp32_shell_cd(line[2] ? line+3 : "/");
  } else if (strcmp(line, "cmp") == 0 ||
             (line[0]=='c' && line[1]=='m' && line[2]=='p' && line[3]==' ')) {
    cp32_shell_cmp(line[3] ? line+4 : "");
#if !CP32_ROOT_RAM
  } else if (strcmp(line,"rmdir")==0 ||
             (line[0]=='r' && line[1]=='m' && line[2]=='d' && line[3]=='i' &&
              line[4]=='r' && (line[5]==' ' || line[5]=='\t'))) {
    cp32_shell_rmdir(line[5] ? line+6 : "");
  } else if (strcmp(line,"df")==0) {
    cp32_shell_df();
  } else if (strcmp(line,"mkdir")==0 ||
             (line[0]=='m' && line[1]=='k' && line[2]=='d' && line[3]=='i' &&
              line[4]=='r' && (line[5]==' ' || line[5]=='\t'))) {
    cp32_shell_mkdir(line[5] ? line+6 : "");
  } else if (strcmp(line,"chmod")==0 ||
             (line[0]=='c' && line[1]=='h' && line[2]=='m' && line[3]=='o' &&
              line[4]=='d' && (line[5]==' ' || line[5]=='\t'))) {
    cp32_shell_chmod(line[5] ? line+6 : "");
  } else if (strcmp(line,"mv")==0 ||
             (line[0]=='m' && line[1]=='v' && (line[2]==' ' || line[2]=='\t'))) {
    cp32_shell_rename(line[2] ? line+3 : "");
  } else if (strcmp(line,"rename")==0 ||
             (line[0]=='r' && line[1]=='e' && line[2]=='n' && line[3]=='a' &&
              line[4]=='m' && line[5]=='e' && (line[6]==' ' || line[6]=='\t'))) {
    cp32_shell_rename(line[6] ? line+7 : "");
  } else if (strcmp(line,"rm")==0 ||
             (line[0]=='r' && line[1]=='m' && (line[2]==' ' || line[2]=='\t'))) {
    cp32_shell_unlink(line[2] ? line+3 : "");
  } else if (strcmp(line,"unlink")==0 ||
             (line[0]=='u' && line[1]=='n' && line[2]=='l' && line[3]=='i' &&
              line[4]=='n' && line[5]=='k' && (line[6]==' ' || line[6]=='\t'))) {
    cp32_shell_unlink(line[6] ? line+7 : "");
  } else if (strcmp(line,"link")==0 ||
             (line[0]=='l' && line[1]=='i' && line[2]=='n' && line[3]=='k' &&
              (line[4]==' ' || line[4]=='\t'))) {
    cp32_shell_link(line[4] ? line+5 : "");
  } else if (!strcmp(line,"cp") ||
             (line[0]=='c' && line[1]=='p' && (line[2]==' ' || line[2]=='\t'))) {
    cp32_shell_copy(line[2] ? line+3 : "");
  } else if (strcmp(line,"truncate")==0 ||
             (line[0]=='t' && line[1]=='r' && line[2]=='u' && line[3]=='n' &&
              line[4]=='c' && line[5]=='a' && line[6]=='t' && line[7]=='e' &&
              (line[8]==' ' || line[8]=='\t'))) {
    cp32_shell_truncate(line[8] ? line+9 : "");
  } else if (strcmp(line,"append")==0 ||
             (line[0]=='a' && line[1]=='p' && line[2]=='p' && line[3]=='e' &&
              line[4]=='n' && line[5]=='d' && (line[6]==' ' || line[6]=='\t'))) {
    cp32_shell_append(line[6] ? line+7 : "");
  } else if (strcmp(line,"create")==0 ||
             (line[0]=='c' && line[1]=='r' && line[2]=='e' && line[3]=='a' &&
              line[4]=='t' && line[5]=='e' && (line[6]==' ' || line[6]=='\t'))) {
    cp32_shell_create(line[6] ? line+7 : "");
  } else if (strcmp(line,"patch")==0 ||
             (line[0]=='p' && line[1]=='a' && line[2]=='t' && line[3]=='c' &&
              line[4]=='h' && (line[5]==' ' || line[5]=='\t'))) {
    cp32_shell_patch(line[5] ? line+6 : "");
#endif
  } else if (strcmp(line, "fsinfo") == 0) {
    cp32_shell_fsinfo();
#if CP32_UPDATE_APPS
  } else if (strcmp(line,"apps")==0) {
    cp32_shell_update_apps();
#endif
  } else if (strcmp(line, "disk") == 0) {
    int result = cp32_shell_disk_check();
    cp32_shell_print("[DISK IPC V125 result=");
    cp32_shell_print_u32((uint32_t)result);
    cp32_shell_print("]\r\n");
  } else if (strcmp(line, "storage") == 0 || strcmp(line, "ramdisk") == 0) {
    cp32_shell_print("[STORAGE " CP32_ROOT_NAME " capacity=");
    cp32_shell_print_u32(cp32_root_capacity());
    cp32_shell_print("]\r\n");
  } else if (line[0] != '\0') {
    cp32_shell_launch(line,2);
  }
}

/* MINIX driver I/O protocol: TASK_REPLY may finish now or suspend the
 * request. After SUSPEND keep the stack buffer live until TTY sends REVIVE. */
CP32_IRAM_EXT static int cp32_shell_tty_io(int operation, char *buffer, int count)
{
  message request;
  int result;
  memset(&request, 0, sizeof(request));
  request.m_type = operation;
  request.TTY_LINE = 0;
  request.PROC_NR = FS_PROC_NR;
  request.COUNT = count;
  request.ADDRESS = buffer;
  result = _sendrec(TTY_PROC_NR, &request);
  if (result != OK) return result;
  if (request.m_source != TTY_PROC_NR || request.m_type != TASK_REPLY ||
      request.REP_PROC_NR != FS_PROC_NR) return EIO;
  if (request.REP_STATUS == SUSPEND) {
    result = _receive(TTY_PROC_NR, &request);
    if (result != OK) return result;
    if (request.m_source != TTY_PROC_NR || request.m_type != REVIVE ||
        request.REP_PROC_NR != FS_PROC_NR) return EIO;
  }
  result = request.REP_STATUS;
  if (result > count || result == SUSPEND) return EIO;
  return result;
}

CP32_IRAM_EXT static void cp32_trace_shell_read(int count)
{
  static unsigned reports;
  if (++reports == 1 || reports % 500 == 0) {
    int saved_ps = lock_save();
    usbj_print("[TTY READ V46 reply="); usbj_print_u32((uint32_t)count);
    usbj_print(" n="); usbj_print_u32(reports); usbj_print("]\r\n");
    restore_lock(saved_ps);
  }
}

CP32_IRAM_EXT void cp32_tty_read_client(void)
{
  char input[64];
  int overflow = 0;
  usbj_print("[TTY user-entry]\r\n");
  for (;;) {
    int count = cp32_shell_tty_io(DEV_READ, input, sizeof(input)), i;
    if (count < 0) panic("shell TTY read failed", count);
    cp32_trace_shell_read(count);
    for (i = 0; i < count; i++) {
      char ch = input[i];
      if (ch == '\n') {
        cp32_tty_line[cp32_tty_line_len] = '\0';
        usbj_print("[TTY line="); usbj_print(cp32_tty_line); usbj_print("]\r\n");
        if (overflow) cp32_shell_print("Command too long\r\n");
        else cp32_shell_command(cp32_tty_line);
        cp32_shell_display("$ ");
        cp32_shell_flush();
        cp32_tty_line_len = 0;
        overflow = 0;
      } else if (ch >= 0x20 && ch <= 0x7E) {
        if (cp32_tty_line_len < sizeof(cp32_tty_line) - 1)
          cp32_tty_line[cp32_tty_line_len++] = ch;
        else overflow = 1;
      }
    }
  }
}
