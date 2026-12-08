/* Run each case in a fresh process, with real V2 inodes, descriptors and the
 * serialized FS reboot service. Only device completion and reset are mocked. */
#include <assert.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include "fproc.h"
#include "io.h"
extern int cp32_shell_reboot(int,const void *,unsigned);
extern int app_main(unsigned,char **,char **,const struct cp32_app_services *);
struct cp32_fproc caller={.pid=2,.fds=CP32_STANDARD_FDS,.root_inode=1,.cwd_inode=1};
static unsigned char disk[65536];
static jmp_buf returned;
static unsigned tracing,reads,writes,syncs,allow_reset,fail_sync,fail_read;
#if !CP32_ROOT_RAM
static unsigned fail_write,commit,read_at;
#endif
static int sync_error=-5;
static const char *scenario,*message;
#if !CP32_ROOT_RAM
static unsigned attempted;
#endif
static char sequence[64];static unsigned length;
static void record(char c){assert(length+1<sizeof(sequence));sequence[length++]=c;sequence[length]=0;}
static int rd(unsigned at,char *out,int n)
{
  assert(at+(unsigned)n<=sizeof(disk));
  if(tracing && ++reads==fail_read)return -1;
#if !CP32_ROOT_RAM
  if(tracing && read_at && at==read_at)return -1;
#endif
  memcpy(out,disk+at,n);return n;
}
#if !CP32_ROOT_RAM
static int wr(unsigned at,const char *in,int n)
{
  assert(at+(unsigned)n<=sizeof(disk));
  if(tracing){record('W');writes++;if(writes==fail_write && !commit)return -1;}
  memcpy(disk+at,in,n);return tracing && writes==fail_write ? -1:n;
}
#endif
int cp32_shell_disk_io(int op,unsigned at,char *buffer,int count)
{
  assert(op==11 && !at && !buffer && !count);record('S');syncs++;
  return syncs==fail_sync ? sync_error:0;
}
void cp32_hardware_reset(void)
{
  assert(allow_reset && length && sequence[length-1]=='S');record('R');longjmp(returned,1);
}
static void reboot_success(void)
{
  allow_reset=1;
  if(!setjmp(returned)){cp32_shell_reboot(CP32_RBT_REBOOT,0,0);assert(0);}
  allow_reset=0;
}
static void restart_trace(void){tracing=1;syncs=writes=reads=length=0;sequence[0]=0;}
static void basic(const char *which)
{
  int fd=cp32_fd_open(rd,sizeof(disk),"/readme");struct cp32_minix_stat before,after;
  assert(fd>=0 && !cp32_fd_fstat(fd,&before));restart_trace();
  if(!strcmp(which,"args")) {
    caller.uid=0;caller.euid=9;
    assert(cp32_shell_reboot(1,0,0)==-1 && cp32_shell_reboot(-1,(void *)1,2)==-1);
    caller.uid=9;caller.euid=0;
    assert(cp32_shell_reboot(0,0,0)==-22 && cp32_shell_reboot(4,0,0)==-22);
    assert(cp32_shell_reboot(1,(void *)1,0)==-22 && cp32_shell_reboot(1,0,1)==-22 && !length);
  } else if(!strcmp(which,"interrupt")) {
    fail_sync=1;sync_error=-4;assert(cp32_shell_reboot(1,0,0)==-4 && !strcmp(sequence,"S"));
  } else {reboot_success();assert(!strcmp(sequence,"SR"));}
  assert(!cp32_fd_fstat(fd,&after) && before.inode==after.inode && !cp32_fd_close(fd));
}
#if !CP32_ROOT_RAM
static void orphan(const char *which,unsigned step)
{
  struct cp32_minix_stat before,ordinary,now;
  int keep=cp32_fd_open(rd,sizeof(disk),"/readme");
  int one=cp32_fd_open_mode(rd,wr,sizeof(disk),"/orphan",CP32_O_RDWR|CP32_O_CREAT,0600);
  int two=cp32_fd_open_mode(rd,wr,sizeof(disk),"/orphan",CP32_O_RDWR,0),dup=cp32_fd_dup(one),replacement;
  assert(keep>=0 && one>=0 && two>=0 && dup>=0 && !cp32_fd_fstat(keep,&ordinary));
  assert(cp32_fd_write(one,"old",3)==3 && !cp32_fd_fstat(two,&before));
  assert(!cp32_minix_unlink(rd,wr,sizeof(disk),"/orphan"));restart_trace();
  if(!strcmp(which,"first")) {
    fail_sync=1;assert(cp32_shell_reboot(1,0,0)==-5 && !strcmp(sequence,"S"));
    assert(!cp32_fd_fstat(one,&now) && now.inode==before.inode && !now.links);
    assert(!cp32_fd_close(two) && !cp32_fd_close(dup) && !cp32_fd_close(one));
  } else if(!strcmp(which,"prewrite")) {
    fail_read=1;assert(cp32_shell_reboot(1,0,0)==-5 && !strcmp(sequence,"S"));
    assert(!cp32_fd_fstat(one,&now) && !now.links && cp32_fd_inode_open(rd,before.inode)==3);
    fail_read=0;restart_trace();reboot_success();assert(!strcmp(sequence,"SWWWSR"));
  } else if(!strcmp(which,"lastclose")) {
    assert(!cp32_fd_close(two) && !cp32_fd_close(dup));fail_read=1;
    assert(cp32_fd_close(one)==-CP32_SUPER_IO);fail_read=0;
    assert(cp32_shell_reboot(1,0,0)==-5 && !strcmp(sequence,"S"));
  } else if(!strcmp(which,"mixed")) {
    tracing=0;
    int second=cp32_fd_open_mode(rd,wr,sizeof(disk),"/second",CP32_O_RDWR|CP32_O_CREAT,0600);
    assert(second>=0 && !cp32_fd_fstat(second,&now));
    struct cp32_minix_super super;assert(!cp32_minix_super_read(rd,sizeof(disk),&super));
    assert(!cp32_minix_unlink(rd,wr,sizeof(disk),"/second"));
    read_at=(2+super.imap_blocks+super.zmap_blocks)*1024+(now.inode-1)*64;restart_trace();
    assert(cp32_shell_reboot(1,0,0)==-5 && !strcmp(sequence,"SWWW"));
    read_at=0;assert(!cp32_fd_file(one) && !cp32_fd_fstat(second,&now) && !now.links);
    restart_trace();reboot_success();assert(!strcmp(sequence,"SWWSR"));
  } else if(!strcmp(which,"linked")) {
    /* A failed directory unlink may have left another linked inode marked. */
    assert(cp32_fd_defer_unlink(rd,wr,ordinary.inode)==1);reboot_success();
    assert(!strcmp(sequence,"SWWWSR") && !cp32_fd_fstat(keep,&now));
  } else if(!strcmp(which,"partial") || !strcmp(which,"committed")) {
    fail_write=step;commit=!strcmp(which,"committed");
    assert(cp32_shell_reboot(1,0,0)==-5 && writes==step && syncs==1);
    assert(!cp32_fd_file(one) && !cp32_fd_file(two) && !cp32_fd_inode_open(rd,before.inode));
    fail_write=0;restart_trace();assert(cp32_shell_reboot(1,0,0)==-5 && !strcmp(sequence,"S"));
    assert(!cp32_fd_close(dup) && !cp32_fd_close(one) && !cp32_fd_close(two));
    assert(cp32_shell_reboot(1,0,0)==-5 && !strcmp(sequence,"SS"));
  } else if(!strcmp(which,"final")) {
    fail_sync=2;assert(cp32_shell_reboot(1,0,0)==-5 && !strcmp(sequence,"SWWWS"));
    assert(cp32_fd_fstat(one,&now)==-CP32_FILE_BAD_FD && !cp32_fd_inode_open(rd,before.inode));
    replacement=cp32_fd_open_mode(rd,wr,sizeof(disk),"/orphan",CP32_O_RDWR|CP32_O_CREAT,0600);
    assert(replacement>=0 && replacement!=one && replacement!=two && replacement!=dup);
    assert(!cp32_fd_fstat(replacement,&now) && now.inode==before.inode);
    assert(cp32_fd_write(replacement,"new",3)==3 && cp32_fd_write(dup,"bad",3)==-CP32_FILE_BAD_FD);
    char bytes[4]={0};assert(cp32_fd_pread(replacement,bytes,3,0)==3 && !strcmp(bytes,"new"));
    int child=cp32_fd_dup(dup);assert(child>=0 && !cp32_fd_file(child));
    struct cp32_fproc worker={.pid=4,.fds=CP32_STANDARD_FDS,.root_inode=1,.cwd_inode=1},forked={0};
    worker.fds[1]=child+1;
    assert(!cp32_fproc_clone(&forked,&worker,5));
    assert(cp32_fproc_file(&forked,rd,wr,sizeof(disk),CP32_APP_WRITE,1,"bad",3)==-9);
    cp32_fproc_exit(&forked);assert(!cp32_fproc_close(&worker,1));
    assert(!cp32_fd_close(one) && !cp32_fd_close(dup) && !cp32_fd_close(two));
    fail_sync=0;restart_trace();reboot_success();assert(!strcmp(sequence,"SR"));
    assert(!cp32_fd_fstat(replacement,&now) && now.links==1 && !cp32_fd_close(replacement));
  } else {reboot_success();assert(!strcmp(sequence,"SWWWSR"));}
  assert(!cp32_fd_fstat(keep,&now) && now.inode==ordinary.inode && !cp32_fd_close(keep));
}
#endif
static int output(const char *,unsigned);
static int app_call(unsigned op,int value,void *data,unsigned count)
{
  if(op==CP32_APP_FD_CAPS)return CP32_CAP_STDFD;
  if(op==CP32_APP_WRITE && value==1 && cp32_fproc_handle(&caller,1)==CP32_TTY_OUTPUT)return output(data,count);
  if(op==CP32_APP_GETUID)return (int)caller.euid;
  if(op==CP32_APP_FORK)return (int)fork();
  if(op==CP32_APP_WAITPID)return (int)waitpid(value,data,0);
  if(op==CP32_APP_SETUID){assert(value==257);caller.euid=caller.uid=257;return 0;}
  if(op==CP32_APP_REBOOT) {
    assert(!data && !count);tracing=1;return cp32_shell_reboot(value,data,count);
  }
#if !CP32_ROOT_RAM
  if(!strcmp(scenario,"orphan-write-error") && op==CP32_APP_WRITE && !attempted++)return -5;
  if(!strcmp(scenario,"orphan-unlink-error") && op==CP32_APP_UNLINK && !attempted++)return -5;
  return cp32_fproc_file(&caller,rd,wr,sizeof(disk),op,value,data,count);
#else
  return cp32_fproc_file(&caller,rd,0,sizeof(disk),op,value,data,count);
#endif
}
static int output(const char *s,unsigned n)
{
  if(n==17 && !memcmp(s,"Reboot checks OK\n",n))message="checked";
  else if(n==17 && !memcmp(s,"Reboot requested\n",n))message="normal";
  else if(n==24 && !memcmp(s,"Orphan reboot requested\n",n))message="orphan";
  else if(n==24 && !memcmp(s,"Orphan reboot read-only\n",n))message="read-only";
  else if(n==21 && !memcmp(s,"Orphan reboot failed\n",n))message="failed";
  else assert(0);
  record('O');return (int)n;
}
static int input(char *s,unsigned n){(void)s;(void)n;return 0;}
static void terminate(int n){_exit(n);}
int main(int argc,char **argv)
{
  assert(argc==4);FILE *f=fopen(argv[1],"rb");assert(f && fread(disk,1,sizeof(disk),f)==sizeof(disk));fclose(f);
  scenario=argv[2];
  if(!strncmp(scenario,"--reboot-",9) || !strncmp(scenario,"orphan-",7)) {
    struct cp32_app_services api={.version=37,.read=input,.write=output,.exit=terminate,.file=app_call};
    char *args[]={"hello",!strncmp(scenario,"orphan-",7) ? "--reboot-orphan":argv[2],0};
    int normal=!strcmp(scenario,"--reboot-now"),probe=!strcmp(args[1],"--reboot-orphan");
    pid_t parent=getpid();allow_reset=normal || (!CP32_ROOT_RAM && !strcmp(scenario,"--reboot-orphan"));
#if !CP32_ROOT_RAM
    static unsigned char maps[2048];memcpy(maps,disk+2048,sizeof(maps));
    if(!strcmp(scenario,"orphan-collision")) {
      int original=cp32_fd_open_mode(rd,wr,sizeof(disk),"/.cp32-reboot",CP32_O_RDWR|CP32_O_CREAT,0600);
      assert(original>=0 && cp32_fd_write(original,"saved",5)==5 && !cp32_fd_close(original));
    }
    if(!strcmp(scenario,"orphan-sync-error"))fail_sync=1;
#endif
    if(!setjmp(returned)) {
      int result=app_main(2,args,0,&api);if(getpid()!=parent)_exit(result);
      if(!probe)assert(!normal && !result && !strcmp(message,"checked") && !strcmp(sequence,"O"));
      else if(CP32_ROOT_RAM)assert(!result && !strcmp(message,"read-only") && !strcmp(sequence,"O"));
      else {
#if !CP32_ROOT_RAM
        assert(result && message && !strcmp(message,"failed"));tracing=0;
        int fd=cp32_fd_open(rd,sizeof(disk),"/.cp32-reboot");
        if(!strcmp(scenario,"orphan-collision")) {
          char kept[6]={0};assert(fd>=0 && cp32_fd_read(fd,kept,5)==5 && !strcmp(kept,"saved") && !cp32_fd_close(fd));
        } else assert(fd==-CP32_FILE_NOT_FOUND && !memcmp(maps,disk+2048,sizeof(maps)));
#endif
      }
    } else if(normal)assert(!strcmp(message,"normal") && !strcmp(sequence,"OSR"));
    else {
#if !CP32_ROOT_RAM
      assert(!strcmp(message,"orphan") && !strcmp(sequence,"OSWWWSR") && !memcmp(maps,disk+2048,sizeof(maps)));
#endif
    }
  } else if(!strcmp(argv[2],"args") || !strcmp(argv[2],"normal") || !strcmp(argv[2],"interrupt"))basic(argv[2]);
#if !CP32_ROOT_RAM
  else orphan(argv[2],(unsigned)atoi(argv[3]));
#endif
  return 0;
}
