/* MINIX V2 protection through the production application FS entry points. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "fproc.h"
#include "io.h"
extern int app_main(unsigned,char **,char **,const struct cp32_app_services *);
static unsigned char disk[65536],before[65536];
static struct cp32_fproc client={.pid=2,.fds=CP32_STANDARD_FDS,.root_inode=1,.cwd_inode=1};
static unsigned now=101,capacity=sizeof(disk),writes;
static int fail_clock,fail_write,printed;
static cp32_disk_writer writer;

static int rd(unsigned offset,char *out,int n)
{ assert(offset<=capacity && (unsigned)n<=capacity-offset);memcpy(out,disk+offset,n);return n; }
static int wr(unsigned offset,const char *in,int n)
{
  assert(offset<=capacity && (unsigned)n<=capacity-offset);
  writes++;if(fail_write==1)return -1;
  memcpy(disk+offset,in,n);return fail_write ? -1:n;
}
static int seconds(unsigned *out){*out=now;return fail_clock;}
static int bridge(unsigned op,int value,void *buffer,unsigned arg)
{
  int r=cp32_fproc_validate(op,buffer,arg,1,UINTPTR_MAX);
  if(r)return r;
  if(op==CP32_APP_UTIME) {
    struct cp32_app_utime_request *q=buffer;
    return cp32_fproc_utime(&client,rd,writer,capacity,q->path,q->atime,q->mtime,now,q->current);
  }
  return cp32_fproc_file(&client,rd,writer,capacity,op,value,buffer,arg);
}
static int output(const char *text,unsigned n)
{
  const char *expected=writer ? "Metadata OK\n":"Metadata read-only OK\n";
  assert(n==strlen(expected) && !memcmp(text,expected,n));printed++;return (int)n;
}
static void terminate(int status){(void)status;assert(0);}
static int input(char *buffer,unsigned count){(void)buffer;(void)count;assert(0);return -1;}
static const struct cp32_app_services services={.version=37,.read=input,.write=output,.file=bridge,.exit=terminate};

int main(int argc,char **argv)
{
  assert(argc==3);FILE *f=fopen(argv[1],"rb");assert(f && fread(disk,1,capacity,f)==capacity);fclose(f);
  writer=strcmp(argv[2],"ram") ? wr:0;
  cp32_fs_time_bind(rd,writer,seconds);
  if(strcmp(argv[2],"checks")) {
    char *args[]={"hello","--meta",0};
    int collision=!strcmp(argv[2],"collision");
    struct cp32_app_stat st;
#if !CP32_ROOT_RAM
    if(collision)assert(cp32_minix_create(rd,writer,capacity,"/.cp32meta","ours",4)==4);
#else
    assert(!writer && !collision);
#endif
    memcpy(before,disk,capacity);
    int status=app_main(2,args,0,&services);
    if(status!=(collision ? 1:0))fprintf(stderr,"%s: status=%d errno=%d\n",argv[2],status,cp32_errno);
    assert(status==(collision ? 1:0));
    if(collision || !writer)assert(!memcmp(before,disk,capacity));
    assert(printed!=collision);
    if(!collision)assert(cp32_stat("/.cp32meta",&st)==-1 && cp32_errno==CP32_ENOENT);
    for(int i=3;i<CP32_FPROC_FDS;i++)assert(!client.fds[i]);
    return 0;
  }
  assert(!cp32_io_init(&services));
  char path[257];
  uintptr_t lo=(uintptr_t)path,hi=lo+sizeof(path);
  memset(path,'x',sizeof(path));path[255]=0;
  assert(!cp32_fproc_validate(CP32_APP_CHOWN,path,65535,lo,hi));
  assert(cp32_fproc_validate(CP32_APP_CHOWN,path,65536,lo,hi)==-22);
  path[255]='x';assert(cp32_fproc_validate(CP32_APP_CHOWN,path,0,lo,hi)==-36);
  assert(cp32_fproc_validate(CP32_APP_CHOWN,path+255,0,lo,hi)==-14);
  assert(cp32_fproc_validate(CP32_APP_CHOWN,0,0,lo,hi)==-14);
  struct cp32_app_stat st,old;
  struct cp32_utimbuf explicit_times={5,17};
  int fd=cp32_open("/readme");assert(fd==3);
  assert(!cp32_chown("/readme",49152,65535));
  assert(!cp32_fstat(fd,&st) && st.uid==49152 && st.gid==65535 && st.ctime==now);
  client.euid=49152;client.egid=65535;client.uid=77;client.gid=23;
  assert(!cp32_chmod("/boot/readme",06751) && !cp32_fstat(fd,&st) && st.mode==0106751);
  client.egid=19;
  assert(!cp32_fchmod(fd,06751) && !cp32_fstat(fd,&st) && st.mode==0104751);
  assert(!cp32_chown("/readme",49152,19));
  assert(!cp32_fstat(fd,&st) && st.mode==0100751 && st.uid==49152 && st.gid==19);
  assert(!cp32_chmod("/readme",06740));
  assert(cp32_chown("/readme",19,19)==-1 && cp32_errno==CP32_EPERM);
  assert(cp32_chown("/readme",49152,20)==-1 && cp32_errno==CP32_EPERM);
  assert(bridge(CP32_APP_CHOWN,-1,"/readme",19)==-22);
  assert(cp32_chown("/readme",65536,0)==-1 && cp32_errno==CP32_EINVAL);
  assert(cp32_chown("/readme",0,65536)==-1 && cp32_errno==CP32_EINVAL);
  assert(cp32_chown(0,0,0)==-1 && cp32_errno==CP32_EFAULT);
  assert(cp32_chown("",0,0)==-1 && cp32_errno==CP32_ENOENT);
  assert(!cp32_utime("/readme",&explicit_times) && !cp32_fstat(fd,&st));
  assert(st.atime==5 && st.mtime==17 && st.ctime==now);
  client.uid=49152;client.euid=99;
  assert(cp32_chmod("/readme",0444)==-1 && cp32_errno==CP32_EPERM);
  assert(cp32_fchmod(fd,0)==-1 && cp32_errno==CP32_EPERM);
  assert(cp32_chown("/readme",49152,19)==-1 && cp32_errno==CP32_EPERM);
  assert(cp32_utime("/readme",&explicit_times)==-1 && cp32_errno==CP32_EPERM);
  assert(cp32_utime("/readme",0)==-1 && cp32_errno==CP32_EACCES);
  client.euid=0;assert(!cp32_chmod("/readme",0060) && !cp32_chmod("/boot",0));
  client.euid=99;
  assert(!cp32_utime("/readme",0));
  assert(cp32_utime("/boot/readme",0)==-1 && cp32_errno==CP32_EACCES);
  assert(cp32_chown("/boot/readme",0,0)==-1 && cp32_errno==CP32_EACCES);
  assert(cp32_chmod("/boot/readme",0777)==-1 && cp32_errno==CP32_EACCES);
  writer=0;
  assert(cp32_chmod("/readme",0777)==-1 && cp32_errno==CP32_EPERM);
  assert(cp32_chown("/readme",99,19)==-1 && cp32_errno==CP32_EROFS);
  assert(cp32_utime("/readme",0)==-1 && cp32_errno==CP32_EROFS);
  assert(cp32_utime("/missing",0)==-1 && cp32_errno==CP32_ENOENT);
  client.euid=0;
  assert(cp32_fchmod(fd,0777)==-1 && cp32_errno==CP32_EROFS);
  writer=wr;assert(!cp32_fchmod(fd,06722));
  assert(!cp32_fstat(fd,&old));memcpy(before,disk,capacity);
  now++;writes=0;fail_clock=1;
  assert(cp32_chown("/readme",55,66)==-1 && cp32_errno==CP32_EIO && !writes);
  fail_clock=0;fail_write=1;
  assert(cp32_chown("/readme",55,66)==-1 && cp32_errno==CP32_EIO && writes==1);
  assert(!memcmp(before,disk,capacity));
  fail_write=2;assert(cp32_chown("/readme",55,66)==-1 && cp32_errno==CP32_EIO);
  assert(!cp32_fstat(fd,&st) && st.uid==55 && st.gid==66 && st.mode==0100722 && st.ctime==now);
  fail_write=0;
  assert(!cp32_chown("/readme",55,66) && !cp32_fstat(fd,&st));
  assert(st.uid==55 && st.gid==66 && st.mode==0100722 && st.ctime==now);
  assert(st.inode==old.inode && st.links==old.links && st.atime==old.atime && st.mtime==old.mtime);
  assert(!cp32_unlink("/readme") && !cp32_unlink("/boot/readme"));
  client.euid=55;assert(!cp32_fchmod(fd,0644));
  assert(!cp32_fstat(fd,&st) && st.mode==0100644 && !st.links && !cp32_close(fd));
  return 0;
}
