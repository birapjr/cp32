/* Exercise the normal FS application operations against the V2 fixture.
 * The root and /boot directories and the two readme hardlinks already exist. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "fproc.h"
#include "abi.h"

static unsigned char disk[65536];
static unsigned writes;
static struct cp32_fproc p={.pid=3,.fds=CP32_STANDARD_FDS,.root_inode=1,.cwd_inode=1};
static int rd(unsigned offset,char *out,int n)
{
  assert(offset<=sizeof(disk) && (unsigned)n<=sizeof(disk)-offset);
  memcpy(out,disk+offset,n);return n;
}
static int wr(unsigned offset,const char *in,int n)
{
  assert(offset<=sizeof(disk) && (unsigned)n<=sizeof(disk)-offset);
  memcpy(disk+offset,in,n);writes++;return n;
}
static void field(unsigned inode,unsigned off,unsigned value)
{
  unsigned char *b=disk+4096+64*(inode-1)+off;
  b[0]=(unsigned char)value;b[1]=(unsigned char)(value>>8);
  cp32_cache_invalidate();
}
static int call(unsigned op,int arg,void *buffer,unsigned length)
{ return cp32_fproc_file(&p,rd,wr,sizeof(disk),op,arg,buffer,length); }
static int open_mode(const char *path,unsigned flags)
{
  struct cp32_app_open_request request={.flags=flags,.mode=0600};
  strcpy(request.path,path);return call(CP32_APP_OPEN_MODE,0,&request,sizeof(request));
}
static int stat_path(const char *path)
{
  struct cp32_app_stat_request q;
  strcpy(q.path,path);return call(CP32_APP_STAT,0,&q,sizeof(q));
}
static void close_file(int fd)
{ assert(fd>=3 && call(CP32_APP_CLOSE,fd,0,0)==0); }

int main(int argc,char **argv)
{
  assert(argc==2);
  FILE *f=fopen(argv[1],"rb");assert(f && fread(disk,1,sizeof(disk),f)==sizeof(disk));fclose(f);
  struct cp32_exec_file file={0};
  char bytes[8];
  field(3,0,0100040);field(3,4,43);field(3,6,71);
  p.uid=43;p.gid=71;p.euid=42;p.egid=71;
  /* Matching real owner has fewer rights than the effective group. */
  assert(call(CP32_APP_ACCESS,4,"/readme",8)==-13);
  int held=call(CP32_APP_OPEN,0,"/readme",8);assert(held==3);
  close_file(open_mode("/readme",CP32_O_RDONLY));
  assert(open_mode("/readme",CP32_O_WRONLY)==-13);
  p.euid=43;
  assert(call(CP32_APP_OPEN,0,"/readme",8)==-13);
  assert(!stat_path("/readme"));
  assert(call(CP32_APP_READ,held,bytes,sizeof(bytes))==(int)sizeof(bytes));close_file(held);
  field(3,0,0106001);
  assert(cp32_fproc_exec_open(&p,rd,sizeof(disk),"/readme",&file)==-13);
  p.euid=82;p.egid=81;
  assert(open_mode("/readme",CP32_O_RDONLY)==-13);
  int image=cp32_fproc_exec_open(&p,rd,sizeof(disk),"/readme",&file);
  assert(file.mode==0106001 && file.uid==43 && file.gid==71 && p.euid==82 && p.egid==81);
  assert(image>=0 && file.size && cp32_fd_read(image,bytes,sizeof(bytes))==(int)sizeof(bytes));
  assert(!cp32_fd_close(image));
  field(3,0,0100000);p.euid=0;
  close_file(call(CP32_APP_OPEN,0,"/readme",8));
  assert(cp32_fproc_exec_open(&p,rd,sizeof(disk),"/readme",&file)==-13);
  assert(cp32_fproc_exec_open(&p,rd,sizeof(disk),"/boot",&file)==-13);
  assert(call(CP32_APP_CHDIR,0,"/readme",8)==-20);
  assert(call(CP32_APP_OPENDIR,0,"/readme",8)==-20);
  /* Reading a directory and searching it are independent. */
  field(2,0,0040004);p.euid=82;
  close_file(call(CP32_APP_OPENDIR,0,"/boot",6));
  assert(call(CP32_APP_CHDIR,0,"/boot",6)==-13 && p.cwd_inode==1);
  assert(stat_path("/boot/missing")==-13);
  assert(cp32_fproc_exec_open(&p,rd,sizeof(disk),"/boot/readme",&file)==-13);
  field(2,0,0040001);
  assert(call(CP32_APP_OPENDIR,0,"/boot",6)==-13);
  assert(!call(CP32_APP_CHDIR,0,"/boot",6));
  field(1,0,0040000);
  assert(stat_path("/boot/readme")==-13 && !stat_path("./readme"));
  assert(call(CP32_APP_OPEN,0,"../readme",10)==-13);
  assert(open_mode("new",CP32_O_CREAT|CP32_O_RDWR)==-13 && !writes);
  assert(open_mode("missing/new",CP32_O_CREAT|CP32_O_RDWR)==-2 && !writes);
  field(2,0,0040003);
#if CP32_ROOT_RAM
  assert(open_mode("new",CP32_O_CREAT|CP32_O_RDWR)==-30 && !writes);
#else
  close_file(open_mode("new",CP32_O_CREAT|CP32_O_RDWR));
  assert(writes);
#endif
  p.euid=0;
  assert(!call(CP32_APP_CHDIR,0,"/",2));
  close_file(call(CP32_APP_OPENDIR,0,"/boot",6));
  assert(!stat_path("/boot/readme"));
#if CP32_ROOT_RAM
  assert(open_mode("/readme",CP32_O_WRONLY)==-30);
#else
  close_file(open_mode("/readme",CP32_O_WRONLY));
#endif
  return 0;
}
