#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "fproc.h"

static unsigned char disk[65536],original[65536];
static struct cp32_minix_super super;
static int fail_read;
static unsigned fail_at_offset;
static int rd(unsigned off,char *p,int n)
{
  assert(off+(unsigned)n<=sizeof(disk));
  if(fail_read || (fail_at_offset && off==fail_at_offset))return -1;
  memcpy(p,disk+off,n);return n;
}
static int wr(unsigned off,const char *p,int n)
{
  assert(off+(unsigned)n<=sizeof(disk));memcpy(disk+off,p,n);return n;
}
static void reset(void)
{ memcpy(disk,original,sizeof(disk));cp32_cache_invalidate(); }
static unsigned number(const char *path)
{
  struct cp32_minix_stat st;assert(!cp32_minix_stat(rd,sizeof(disk),path,&st));return st.inode;
}
static void check(unsigned root,unsigned cwd,const char *expected)
{
  char out[256];unsigned size=(unsigned)strlen(expected)+1;
  assert(!cp32_fs_getcwd(rd,sizeof(disk),root,cwd,out,size) && !strcmp(out,expected));
  memset(out,'!',sizeof(out));
  assert(cp32_fs_getcwd(rd,sizeof(disk),root,cwd,out,size-1)==-CP32_FILE_RANGE);
  for(unsigned i=0;i<sizeof(out);i++)assert(out[i]=='!');
}
static void rejected(unsigned root,unsigned cwd,int error)
{
  char out[256];memset(out,'!',sizeof(out));
  assert(cp32_fs_getcwd(rd,sizeof(disk),root,cwd,out,sizeof(out))==-error);
  for(unsigned i=0;i<sizeof(out);i++)assert(out[i]=='!');
}
/* Offsets are for the fixture's single-zone test directories. */
static unsigned entry(unsigned parent,const char *wanted)
{
  struct cp32_minix_dir dir;char name[15];unsigned ino;
  assert(!cp32_fs_open_directory(rd,&super,parent,&dir) && dir.size<=1024);
  while(cp32_minix_root_next(&dir,&ino,name)>0)
    if(!strcmp(name,wanted))return dir.zones[0]*1024+dir.position-16;
  assert(0);return 0;
}
static void change_ino(unsigned at,unsigned ino)
{ disk[at+super.swapped]=ino;disk[at+!super.swapped]=ino>>8; }
static void name_at(unsigned at,const char *name)
{ memset(disk+at+2,0,14);memcpy(disk+at+2,name,strlen(name)); }
static void paths(void)
{
  reset();check(1,1,"/");check(1,2,"/boot");check(2,2,"/");rejected(2,1,CP32_FILE_NOT_FOUND);
  rejected(0,1,CP32_SUPER_INVALID);rejected(1,0,CP32_SUPER_INVALID);
  rejected(1,3,CP32_FILE_NOT_DIR);rejected(3,2,CP32_FILE_NOT_DIR);
  fail_read=1;rejected(1,2,CP32_SUPER_IO);fail_read=0;
  assert(!cp32_minix_mkdir(rd,wr,sizeof(disk),"/boot/12345678901234"));
  unsigned leaf=number("/boot/12345678901234");
  check(1,leaf,"/boot/12345678901234");check(2,leaf,"/12345678901234");
  fail_at_offset=entry(1,"boot");rejected(1,leaf,CP32_SUPER_IO);fail_at_offset=0;
  assert(!cp32_minix_move(rd,wr,sizeof(disk),"/boot/12345678901234","/moved"));
  check(1,leaf,"/moved");rejected(2,leaf,CP32_FILE_NOT_FOUND);
  assert(!cp32_minix_move(rd,wr,sizeof(disk),"/moved","/boot/again"));
  assert(!cp32_minix_move(rd,wr,sizeof(disk),"/boot","/renamed"));
  check(1,leaf,"/renamed/again");check(2,leaf,"/again");
}
static void corrupt(void)
{
  reset();unsigned dot=entry(2,"."),up=entry(2,".."),boot=entry(1,"boot"),readme=entry(1,"readme");
  change_ino(dot,1);rejected(1,2,CP32_SUPER_INVALID);
  reset();name_at(dot,"..");rejected(1,2,CP32_SUPER_INVALID);
  reset();name_at(up,"no-parent");rejected(1,2,CP32_SUPER_INVALID);
  reset();change_ino(up,2);rejected(1,2,CP32_SUPER_INVALID);
  reset();change_ino(boot,0);rejected(1,2,CP32_FILE_NOT_FOUND);
  reset();change_ino(readme,2);rejected(1,2,CP32_SUPER_INVALID);
  reset();change_ino(boot,3);change_ino(readme,2);name_at(readme,"boot");rejected(1,2,CP32_SUPER_INVALID);
  reset();name_at(boot,"bad/name");rejected(1,2,CP32_SUPER_UNSUPPORTED);
  /* A two-directory cycle with otherwise valid upward and downward links. */
  reset();assert(!cp32_minix_mkdir(rd,wr,sizeof(disk),"/boot/sub"));
  unsigned sub=number("/boot/sub");
  assert(!cp32_minix_mkdir(rd,wr,sizeof(disk),"/boot/sub/back"));
  change_ino(up,sub);change_ino(entry(sub,"back"),2);rejected(1,sub,CP32_SUPER_INVALID);
}
static void lengths(void)
{
  char shortpath[64]="",full[256]="";unsigned dirs[19]={1},locations[18];
  reset();
  for(unsigned i=0;i<18;i++) {
    strcat(shortpath,"/d");assert(!cp32_minix_mkdir(rd,wr,sizeof(disk),shortpath));
    dirs[i+1]=number(shortpath);locations[i]=entry(dirs[i],"d");
  }
  for(unsigned i=0;i<18;i++) {
    name_at(locations[i],"12345678901234");
    if(i<17)strcat(full,"/12345678901234");
  }
  assert(strlen(full)==255);check(1,dirs[17],full);rejected(1,dirs[18],CP32_FILE_NAME);
  check(dirs[1],dirs[18],full);
}
static void lifetimes(void)
{
  struct cp32_fproc active={.pid=2,.root_inode=4,.cwd_inode=5},other={.pid=3,.root_inode=6,.cwd_inode=7};
  struct cp32_fproc saved={.pid=4,.root_inode=8,.cwd_inode=9},clone={0};
  cp32_fproc_suspended=&saved;
  for(unsigned i=4;i<=9;i++)assert(cp32_fproc_dir_busy(i,&active,&other));
  assert(!cp32_fproc_dir_busy(0,&active,&other) && !cp32_fproc_dir_busy(10,&active,&other));
  assert(!cp32_fproc_clone(&clone,&saved,11));clone.suspended=&saved;cp32_fproc_suspended=&clone;
  cp32_fproc_exit(&saved);cp32_fproc_exec(&clone);
  assert(cp32_fproc_dir_busy(8,0,0) && cp32_fproc_dir_busy(9,0,0));
  clone.cwd_inode=6;assert(!cp32_fproc_dir_busy(9,0,0));
  cp32_fproc_exit(&clone);assert(!cp32_fproc_dir_busy(8,0,0));cp32_fproc_suspended=0;
}
int main(int argc,char **argv)
{
  assert(argc==2);FILE *f=fopen(argv[1],"rb");assert(f && fread(original,1,sizeof(disk),f)==sizeof(disk));fclose(f);
  reset();assert(!cp32_minix_super_read(rd,sizeof(disk),&super));
  paths();corrupt();lengths();lifetimes();
  puts("getcwd: root-relative paths, live rename, malformed links, boundaries, and directory references pass");
}
