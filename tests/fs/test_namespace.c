/* Exercise the normal FS application entry against an in-memory V2 root.
 * Disk writes are counted even when an operation eventually fails. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "fproc.h"
#include "abi.h"

static unsigned char disk[65536];
static unsigned writes;
static struct cp32_fproc p={.pid=4,.fds=CP32_STANDARD_FDS,.root_inode=1,.euid=41,.egid=52,.cwd_inode=1};
static int rd(unsigned at,char *out,int n)
{ assert(n>=0 && at<=sizeof(disk)-(unsigned)n);memcpy(out,disk+at,n);return n; }
static int wr(unsigned at,const char *in,int n)
{ assert(n>=0 && at<=sizeof(disk)-(unsigned)n);memcpy(disk+at,in,n);writes++;return n; }
static cp32_disk_writer writer=wr;
static void field(unsigned ino,unsigned off,unsigned val)
{
  unsigned char *b=disk+4096+64*(ino-1)+off;
  b[0]=(unsigned char)val;b[1]=(unsigned char)(val>>8);cp32_cache_invalidate();
}
static int entry(unsigned op,const char *a,const char *b)
{
  struct cp32_app_open_request dir;
  struct cp32_app_link_request pair;
  void *q=(void *)a;
  if(b){strcpy(pair.source,a);strcpy(pair.destination,b);q=&pair;}
  if(op==CP32_APP_MKDIR){strcpy(dir.path,a);dir.flags=0;dir.mode=0700;q=&dir;}
  return cp32_fproc_file(&p,rd,writer,sizeof(disk),op,0,q,0);
}
static void deny(unsigned op,const char *a,const char *b,int error)
{
  unsigned before=writes;
  assert(entry(op,a,b)==error && before==writes);
}

int main(int argc,char **argv)
{
  assert(argc==2);
  FILE *f=fopen(argv[1],"rb");assert(f && fread(disk,1,sizeof(disk),f)==sizeof(disk));fclose(f);
  /* Real IDs are root. Effective owner matches root's inode, whose group
   * bits grant W|X while owner bits grant only X. */
  field(1,4,41);field(1,6,52);field(1,0,0040133);
  field(2,0,0040003);field(3,0,0100000);
  deny(CP32_APP_MKDIR,"/new",0,-13);
  deny(CP32_APP_UNLINK,"/readme",0,-13);
  deny(CP32_APP_RMDIR,"/boot",0,-13);
  deny(CP32_APP_LINK,"/boot/readme","/alias",-13);
  deny(CP32_APP_RENAME,"/readme","/boot/moved",-13);
  deny(CP32_APP_RENAME,"/boot/readme","/readme",-13);
  deny(CP32_APP_RENAME_NOREPLACE,"/boot/readme","/alias",-13);
  deny(CP32_APP_LINK,"/boot","/boot/diralias",-1);
  deny(CP32_APP_UNLINK,"/boot",0,-1);
  deny(CP32_APP_LINK,"/missing","/boot/alias",-2);
  deny(CP32_APP_MKDIR,"/absent/child",0,-2);
  deny(CP32_APP_MKDIR,"/boot/readme",0,-17);
  deny(CP32_APP_RMDIR,"/boot/.",0,-22);
  field(2,0,0040002);
  deny(CP32_APP_MKDIR,"/boot/new",0,-13);
  deny(CP32_APP_LINK,"/boot/../readme","/alias",-13);
  deny(CP32_APP_LINK,"/boot/./missing","/alias",-13);
  deny(CP32_APP_RENAME,"/boot/../readme","/boot/new",-13);
  /* A held cwd bypasses ancestors above it, including a since-locked root. */
  p.cwd_inode=2;field(1,0,0040000);field(2,0,0040003);
  deny(CP32_APP_MKDIR,"/boot/new",0,-13);
  deny(CP32_APP_MKDIR,"../new",0,-13);
  writer=0;
  deny(CP32_APP_MKDIR,"new",0,-30);
  deny(CP32_APP_UNLINK,"readme",0,-30);
  deny(CP32_APP_LINK,"readme","alias",-30);
  deny(CP32_APP_RENAME_NOREPLACE,"readme","alias",-30);
  deny(CP32_APP_RENAME,"readme","alias",-30);
  deny(CP32_APP_RMDIR,"readme",0,-20);
  field(1,0,0040777);deny(CP32_APP_RMDIR,"/boot",0,-30);
  writer=wr;
#if CP32_ROOT_RAM
  deny(CP32_APP_MKDIR,"new",0,-30);
  deny(CP32_APP_LINK,"readme","alias",-30);
#else
  /* No source read, file write, directory read, or target-directory execute
   * permission is needed to change its name in an authorized parent. */
  struct cp32_minix_stat st,a;
  assert(!entry(CP32_APP_LINK,"readme","alias"));
  assert(!cp32_minix_stat(rd,sizeof(disk),"/boot/alias",&a) && a.inode==3);
  assert(!entry(CP32_APP_RENAME_NOREPLACE,"alias","second"));
  assert(!entry(CP32_APP_RENAME,"second","/moved"));
  assert(!entry(CP32_APP_UNLINK,"/moved",0));
  assert(!entry(CP32_APP_MKDIR,"empty",0));
  assert(!cp32_minix_stat(rd,sizeof(disk),"/boot/empty",&st));
  assert(st.uid==41 && st.gid==52);field(st.inode,0,0040000);
  assert(!entry(CP32_APP_RMDIR,"empty",0));
  assert(cp32_minix_create(rd,wr,sizeof(disk),"/victim","v",1)==1);
  assert(cp32_minix_create(rd,wr,sizeof(disk),"/boot/source","s",1)==1);
  assert(!cp32_minix_stat(rd,sizeof(disk),"/victim",&st));
  assert(!cp32_minix_stat(rd,sizeof(disk),"/boot/source",&a));
  field(1,0,0040111);deny(CP32_APP_RENAME,"source","/victim",-13);
  assert(!cp32_minix_stat(rd,sizeof(disk),"/victim",&a) && a.inode==st.inode);
  field(1,0,0040777);field(2,0,0040001);deny(CP32_APP_RENAME,"source","/victim",-13);
  field(2,0,0040003);assert(!entry(CP32_APP_RENAME,"source","/victim"));
  assert(!cp32_minix_stat(rd,sizeof(disk),"/victim",&a) && a.inode!=st.inode);
  assert(cp32_minix_stat(rd,sizeof(disk),"/boot/source",&a)==-CP32_FILE_NOT_FOUND);
  p.euid=0;field(1,0,0040000);field(2,0,0040000);
  assert(!entry(CP32_APP_UNLINK,"/victim",0));
#endif
  puts("namespace: effective IDs, searched prefixes, both parents, zero-write denials and read-only checks pass");
}
