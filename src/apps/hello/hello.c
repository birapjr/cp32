#include "abi.h"
#include "../lib/io.h"
#include <stdint.h>
static const char greeting[]="Hello from a CP32 application!\n";
/* Keep BSS in the fixture so the eventual loader must zero it. */
static volatile unsigned started;
static __attribute__((noinline)) int same_string(const char *a,const char *b)
{
  while(*a && *a==*b){a++;b++;}
  return *a==*b;
}
static int option(unsigned argc,char **argv,const char *name)
{
  return argc==2 && same_string(argv[1],name);
}
/* Current concurrent-process acceptance suite. No manual input or files. */
static volatile unsigned received,acknowledged;
static void receive_signal(int sig)
{
  if(sig==CP32_SIGUSR1)received++;
  if(sig==CP32_SIGUSR2)acknowledged++;
}
static int handlers(void)
{
  received=acknowledged=0;
  return cp32_signal_handler(CP32_SIGUSR1,receive_signal)<0 ||
         cp32_signal_handler(CP32_SIGUSR2,receive_signal)<0;
}
static void burn(unsigned count)
{
  volatile unsigned value=17;
  while(count--)value=value*1664525U+1013904223U;
}
static int collect(int pid,int expected)
{
  int status,r;
  do {r=cp32_waitpid(pid,&status,0);} while(r<0 && cp32_errno==CP32_EINTR);
  return r==pid && status==expected ? 0:-1;
}
static int break_test(const struct cp32_app_services *s)
{
  uintptr_t base=(uintptr_t)s->sbrk(0);
  unsigned char *data=(unsigned char *)base;
  unsigned i;
  int pid;
  if(!base || base>UINTPTR_MAX-37 || cp32_brk((void *)base) ||
     cp32_brk((void *)(base+37)) || (uintptr_t)s->sbrk(0)!=base+37)return 1;
  for(i=0;i<37;i++) {
    if(data[i])return 2;
    data[i]=(unsigned char)(i+1);
  }
  if(cp32_brk((void *)(base-1))!=-1 || cp32_errno!=CP32_ENOMEM ||
     cp32_brk((void *)UINTPTR_MAX)!=-1 || cp32_errno!=CP32_ENOMEM ||
     (uintptr_t)s->sbrk(0)!=base+37)return 3;
  pid=cp32_fork();
  if(pid<0)return 4;
  if(!pid) {
    if((uintptr_t)s->sbrk(0)!=base+37 || cp32_brk((void *)(base+2)) ||
       cp32_brk((void *)(base+37)) || data[0]!=1 || data[1]!=2)return 5;
    for(i=2;i<37;i++)if(data[i])return 6;
    data[0]=255;
    return cp32_brk((void *)base) ? 7:0;
  }
  if(collect(pid,0) || (uintptr_t)s->sbrk(0)!=base+37)return 8;
  for(i=0;i<37;i++)if(data[i]!=i+1)return 9;
  if(cp32_brk((void *)base) || (uintptr_t)s->sbrk(0)!=base)return 10;
  return cp32_write(1,"Absolute brk OK\n",16)==16 ? 0:11;
}

static int wait_signal(volatile unsigned *value)
{
  unsigned spins=0;
  /* No yield, IPC or clock query here: progress requires timer preemption. */
  while(!*value)if(++spins==100000000U)return -1;
  return 0;
}
static int process_test(const struct cp32_app_services *s)
{
  int children[8],n,pid,i,round,error,capacity=-1,parent=s->getpid();
  struct cp32_app_times begin,end;
  volatile unsigned canary=0x13579bdfU;
  if(handlers() || cp32_times(&begin))return 210;
  pid=cp32_fork();if(pid<0)return 211;
  if(!pid) {
    canary=0x2468ace0U;
    if(wait_signal(&acknowledged))s->exit(1);
    if(cp32_times(&begin))s->exit(4);
    burn(2000000);
    if(cp32_times(&end) || end.user==begin.user)s->exit(5);
    if(cp32_kill(parent,CP32_SIGUSR1))s->exit(2);
    s->exit(canary==0x2468ace0U ? 7:3);
  }
  if(cp32_kill(pid,CP32_SIGUSR2) || wait_signal(&received) ||
     canary!=0x13579bdfU || cp32_times(&end) || end.user==begin.user ||
     collect(pid,7<<8))return 212;
  /* Two independently live siblings, then repeated memory/slot exhaustion.
   * Children spin in application code until SIGKILL; parent never yields. */
  for(round=0;round<2;round++) {
    for(n=0;n<8;n++) {
      pid=cp32_fork();
      if(pid<0)break;
      if(!pid){for(;;)burn(10000);}
      children[n]=pid;
    }
    error=n<2 || (n<8 && cp32_errno!=CP32_ENOMEM && cp32_errno!=CP32_EAGAIN) ? 213:0;
    if(capacity>=0 && capacity!=n)error=214;
    capacity=n;
    for(i=0;i<n;i++)if(cp32_waitpid(children[i],0,CP32_WNOHANG)!=0)error=215;
    for(i=0;i<n;i++)if(cp32_kill(children[i],CP32_SIGKILL))error=216;
    for(i=n-1;i>=0;i--)if(collect(children[i],CP32_SIGKILL))error=217;
    if(error)return error;
    if(cp32_waitpid(-1,0,CP32_WNOHANG)!=-1 || cp32_errno!=CP32_ECHILD)return 218;
  }
  pid=cp32_fork();if(pid<0)return 219;if(!pid)s->exit(8);
  if(collect(pid,8<<8))return 220;
  return cp32_write(1,"Concurrent process OK\n",22)==22 ? 0:221;
}
static int signal_sender(const struct cp32_app_services *s,int parent)
{
  struct cp32_app_times begin,now;
  acknowledged=0;
  if(cp32_times(&begin))s->exit(1);
  do {
    burn(100000);
    if(cp32_kill(parent,CP32_SIGUSR1))s->exit(2);
    if(cp32_times(&now))s->exit(3);
    if(now.uptime-begin.uptime>300)s->exit(4);
  } while(!acknowledged);
  s->exit(0);return 0;
}
/* Copy the small exec utility into an exclusively created inode. It loads
 * ordinary /boot/hello, so the child verifies IDs through two real execs. */
static int setexec_test(void)
{
  const char *path="/.cp32setexec";
  const char *next[]={"exec","/boot/hello","--setexec-child",0};
  char bytes[64];int child,in,n,result=0;
  int out=cp32_open_flags(path,CP32_O_CREAT|CP32_O_EXCL|CP32_O_WRONLY,0600);
  if(out<0) {
    if(cp32_errno!=CP32_EROFS)return 1;
    return cp32_write(1,"Set-ID exec read-only\n",22)==22 ? 0:2;
  }
  in=cp32_open("/boot/exec");
  if(in<0)result=3;
  else {
    while((n=cp32_read(in,bytes,sizeof(bytes)))>0)
      if(cp32_write(out,bytes,(unsigned)n)!=n){result=4;break;}
    if(n<0)result=4;
    if(cp32_close(in))result=4;
  }
  if(!result && (cp32_chown(path,123,456) || cp32_fchmod(out,06111)))result=5;
  if(cp32_close(out))result=6;
  if(!result) {
    child=cp32_fork();
    if(child<0)result=7;
    else if(!child) {
      if(cp32_setgid(41) || cp32_setuid(42) || cp32_open(path)!=-1 ||
         cp32_errno!=CP32_EACCES)return 8;
      cp32_execv(path,next);return 9;
    } else {
      int status,waited;
      do {waited=cp32_waitpid(child,&status,0);} while(waited<0 && cp32_errno==CP32_EINTR);
      result=waited==child && CP32_WIFEXITED(status) ? CP32_WEXITSTATUS(status):10;
    }
  }
  if(cp32_unlink(path))return 11;
  if(result)return result;
  return cp32_write(1,"Set-ID exec OK\n",15)==15 ? 0:12;
}
static int setexec_child(void)
{
  if(cp32_getuid()!=42 || cp32_getgid()!=41 || cp32_geteuid()!=123 || cp32_getegid()!=456)return 13;
  /* Only the file owner can chmod here. The real IDs cannot read the file. */
  if(cp32_chmod("/.cp32setexec",06111) || cp32_access("/.cp32setexec",CP32_R_OK)!=-1 ||
     cp32_errno!=CP32_EACCES)return 14;
  return 0;
}
/* Exercise the public descriptor calls across fork and a real image replacement. */
static int stdfd_type(int fd)
{
  struct cp32_winsize w;
  return cp32_ioctl(fd,CP32_TIOCGWINSZ,&w) ? cp32_errno:0;
}
/* Read the accepted line through fd 6 while the original stdin is closed. */
static int stdfd_line(void)
{
  char line[64],c;
  unsigned used=0;
  int kind=stdfd_type(0),n;
  if((kind && kind!=CP32_ENOTTY) || cp32_dup2(0,6)!=6 || cp32_close(0) ||
     stdfd_type(0)!=CP32_EBADF || stdfd_type(6)!=kind)return 1;
  if(cp32_write(1,"fd 6 ready\n",11)!=11)return 2;
  do {
    n=cp32_read(6,&c,1);
    if(n<0 && cp32_errno==CP32_EINTR)continue;
    if(n<0 || used==sizeof(line)-1)return 3;
    if(!n || c=='\n')break;
    line[used++]=c;
  }while(1);
  line[used]=0;
  if(cp32_close(6) || (kind ? !(used>=5 && line[0]=='C' && line[1]=='P' && line[2]=='3' &&
     line[3]=='2' && line[4]==' '):!same_string(line,"alias")))return 4;
  return cp32_write(1,"Alias read OK\n",14)==14 ? 0:5;
}
static int stdfd_after_exec(void)
{
  char byte;
  if(stdfd_type(1)!=CP32_EBADF || stdfd_type(3)!=CP32_EBADF || stdfd_type(6))return 21;
  if(stdfd_type(0)!=CP32_ENOTTY || stdfd_type(2)!=CP32_ENOTTY || cp32_lseek(2,0,1)!=2)return 22;
  if(cp32_fcntl(0,CP32_F_SETFL,CP32_O_NONBLOCK) ||
     !(cp32_fcntl(2,CP32_F_GETFL,0)&CP32_O_NONBLOCK))return 23;
  if((cp32_fcntl(0,CP32_F_GETFL,0)&3)==CP32_O_RDONLY)
    return cp32_read(2,&byte,1)==1 && byte=='3' ? 0:24;
  return cp32_write(2,"Z",1)==1 ? 0:25;
}
static int stdfd_child(int file,int writable)
{
  const char *args[]={"hello","--stdfd-child",0};
  char byte;
  if(cp32_fcntl(file,CP32_F_GETFD,0)!=CP32_FD_CLOEXEC || stdfd_type(1) || stdfd_type(2))return 11;
  if(cp32_close(1) || stdfd_type(1)!=CP32_EBADF || cp32_fcntl(2,CP32_F_DUPFD,0)!=1)return 12;
  if(cp32_close(0) || stdfd_type(0)!=CP32_EBADF || cp32_dup(2)!=0 ||
     (cp32_fcntl(0,CP32_F_GETFL,0)&3)!=CP32_O_WRONLY)return 13;
  if(cp32_dup2(1,6)!=6 || stdfd_type(6) || cp32_close(2) || stdfd_type(2)!=CP32_EBADF)return 14;
  if(cp32_dup2(file,0)!=0 || cp32_dup2(file,1)!=1 || stdfd_type(0)!=CP32_ENOTTY ||
     stdfd_type(1)!=CP32_ENOTTY || cp32_fcntl(0,CP32_F_GETFD,0)!=0 ||
     cp32_write(2,"!",1)!=-1 || cp32_errno!=CP32_EBADF)return 15;
  if(writable ? cp32_write(1,"A",1)!=1:(cp32_read(1,&byte,1)!=1 || byte!='C'))return 16;
  if(cp32_dup2(6,1)!=1 || stdfd_type(1) || cp32_dup2(file,2)!=2 || stdfd_type(2)!=CP32_ENOTTY)return 17;
  if(writable ? cp32_write(2,"B",1)!=1:(cp32_read(0,&byte,1)!=1 || byte!='P'))return 18;
  if(cp32_lseek(file,0,1)!=2 || cp32_fcntl(1,CP32_F_SETFD,CP32_FD_CLOEXEC) ||
     cp32_dup2(1,1)!=1 || cp32_fcntl(1,CP32_F_GETFD,0)!=CP32_FD_CLOEXEC)return 20;
  cp32_execv("/boot/hello",args);
  return 19;
}
static int stdfd_test(void)
{
  const char *path="/.cp32stdfd";
  char data[3];
  int file,child,status,waited,result=0,writable=1;
  int original=stdfd_type(0);
  if((original && original!=CP32_ENOTTY) || stdfd_type(1) || stdfd_type(2))return 1;
  file=cp32_open_flags(path,CP32_O_RDWR|CP32_O_CREAT|CP32_O_EXCL,0600);
  if(file<0) {
    if(cp32_errno!=CP32_EROFS)return 2;
    writable=0;file=cp32_open("/readme");
  }
  if(file<0)return 3;
  if(file!=3 || cp32_fcntl(file,CP32_F_SETFD,CP32_FD_CLOEXEC))result=4;
  else if((child=cp32_fork())<0)result=5;
  else if(!child)return stdfd_child(file,writable);
  else {
    do {waited=cp32_waitpid(child,&status,0);} while(waited<0 && cp32_errno==CP32_EINTR);
    if(waited!=child || !CP32_WIFEXITED(status))result=6;
    else if((result=CP32_WEXITSTATUS(status))==0) {
      if(stdfd_type(0)!=original || stdfd_type(1) || stdfd_type(2) || stdfd_type(6)!=CP32_EBADF ||
         cp32_fcntl(file,CP32_F_GETFD,0)!=CP32_FD_CLOEXEC ||
         !(cp32_fcntl(file,CP32_F_GETFL,0)&CP32_O_NONBLOCK))result=7;
      else if(cp32_lseek(file,0,1)!=3 || cp32_lseek(file,0,0) || cp32_read(file,data,3)!=3 ||
              data[0]!=(writable?'A':'C') || data[1]!=(writable?'B':'P') || data[2]!=(writable?'Z':'3'))result=8;
    }
  }
  if(cp32_close(file))result=9;
  if(writable && cp32_unlink(path))return 10;
  if(result)return result;
  return cp32_write(1,"Std fd OK\n",10)==10 ? 0:26;
}
static int terminal_test(void)
{
  struct cp32_termios before,after;
  struct cp32_winsize window;
  unsigned i;
  int fd,result,redirected=0;
  if(cp32_ioctl(1,CP32_TIOCGWINSZ,&window) || window.ws_col!=16 || window.ws_row!=12 ||
     window.ws_xpixel!=240 || window.ws_ypixel!=135)return 1;
  if(cp32_ioctl(1,CP32_TCGETS,&before) || cp32_ioctl(2,CP32_TCSETS,&before) ||
     cp32_ioctl(2,CP32_TCGETS,&after))return 2;
  for(i=0;i<sizeof(before);i++)
    if(((unsigned char *)&before)[i]!=((unsigned char *)&after)[i])return 3;
  if(cp32_ioctl(0,CP32_TCGETS,&after)) {
    if(cp32_errno!=CP32_ENOTTY)return 4;
    redirected=1;
  }
  fd=cp32_open("/readme");
  if(fd<0)return 5;
  result=cp32_ioctl(fd,CP32_TIOCGWINSZ,&window);
  if(result!=-1 || cp32_errno!=CP32_ENOTTY){cp32_close(fd);return 6;}
  if(cp32_close(fd) || cp32_ioctl(fd,CP32_TIOCGWINSZ,&window)!=-1 || cp32_errno!=CP32_EBADF)return 7;
  if(redirected)cp32_write(1,"stdin file\n",11);
  return cp32_write(1,"TTY OK 16x12 240x135\n",21)==21 ? 0:8;
}
/* Test metadata only on a file this invocation created exclusively. */
static int metadata_test(void)
{
  const char *path="/.cp32meta";
  struct cp32_utimbuf times={11,23};
  struct cp32_app_stat st;
  int result=0,fd=cp32_open_flags(path,CP32_O_RDWR|CP32_O_CREAT|CP32_O_EXCL,0600);
  if(fd<0) {
    if(cp32_errno!=CP32_EROFS)return 1;
    return cp32_write(1,"Metadata read-only OK\n",22)==22 ? 0:2;
  }
  if(cp32_fchmod(fd,06740) || cp32_stat(path,&st) || (st.mode&07777)!=06740)result=3;
  else if(cp32_chown(path,123,456) || cp32_fstat(fd,&st) ||
          st.uid!=123 || st.gid!=456 || (st.mode&07777)!=0740)result=4;
  else if(cp32_chmod(path,0640) || cp32_utime(path,&times) || cp32_fstat(fd,&st) ||
          (st.mode&07777)!=0640 || st.atime!=11 || st.mtime!=23)result=5;
  if(cp32_close(fd))result=6;
  if(cp32_unlink(path))result=7;
  if(result)return result;
  return cp32_write(1,"Metadata OK\n",12)==12 ? 0:8;
}
/* Exercise both names through the real FS. Renaming a file to itself leaves
 * its directory entry and link count unchanged on writable media. */
static int namespace_test(void)
{
  if(cp32_chdir("/boot"))return 1;
  if(cp32_mkdir("hello",0700)!=-1 || cp32_errno!=CP32_EEXIST)return 2;
  if(cp32_link("hello","hello")!=-1 || cp32_errno!=CP32_EEXIST)return 3;
  if(cp32_unlink("hello/child")!=-1 || cp32_errno!=CP32_ENOTDIR)return 4;
  if(cp32_rmdir("hello")!=-1 || cp32_errno!=CP32_ENOTDIR)return 5;
  if(cp32_rename("hello","hello") && cp32_errno!=CP32_EROFS)return 6;
  return cp32_write(1,"Namespace checks OK\n",20)==20 ? 0:7;
}
/* Opening the shipped 0444 README for writing exercises root's effective
 * rights without writing any bytes. Recovery media reports EROFS. */
static int permissions_test(void)
{
  struct cp32_app_stat path,opened;
  int fd,dir;
  if(cp32_chdir("/boot") || cp32_stat("../readme",&path))return 1;
  dir=cp32_opendir(".");if(dir<0 || cp32_close(dir))return 2;
  fd=cp32_open("../readme");
  if(fd<0 || cp32_fstat(fd,&opened) || opened.inode!=path.inode || cp32_close(fd))return 3;
  fd=cp32_open_flags("../readme",CP32_O_WRONLY,0);
  if(fd<0) {
    if(cp32_errno!=CP32_EROFS)return 4;
  } else if(cp32_close(fd))return 5;
  return cp32_write(1,"Effective permissions OK\n",25)==25 ? 0:6;
}
static int access_test(void)
{
  int r;
  if(cp32_access("/boot/hello",CP32_R_OK|CP32_X_OK) || cp32_access("/readme",CP32_R_OK))return 1;
  if(cp32_access("/readme",CP32_X_OK)!=-1 || cp32_errno!=CP32_EACCES)return 2;
  if(cp32_access("/readme/..",CP32_F_OK)!=-1 || cp32_errno!=CP32_ENOTDIR)return 3;
  if(cp32_chdir("/boot") || cp32_access("./../readme",CP32_F_OK) ||
     cp32_access(".cp32-noaccess",CP32_F_OK)!=-1 || cp32_errno!=CP32_ENOENT)return 4;
  r=cp32_access("/readme",CP32_W_OK);
  if(!r)return cp32_write(1,"Access OK (writable)\n",21)==21 ? 0:5;
  if(cp32_errno!=CP32_EROFS)return 6;
  return cp32_write(1,"Access OK (read-only)\n",22)==22 ? 0:7;
}
static volatile unsigned action_calls,action_error;
static int action_pid;
static void action_handler(int sig)
{
  struct cp32_sigaction current;
  unsigned mask;
  if(cp32_sigprocmask(CP32_SIG_SETMASK,0,&mask) || cp32_sigaction(sig,0,&current)) {
    action_error=1;return;
  }
  action_calls++;
  if(sig==CP32_SIGUSR1) {
    if(mask!=CP32_SIGTERM_MASK || current.handler!=action_handler)action_error=2;
    if(action_calls==1 && (cp32_kill(action_pid,sig) || action_calls!=2))action_error=3;
  } else if(mask!=CP32_SIGSET(CP32_SIGUSR2) || current.handler)action_error=4;
}
static int sigaction_test(const struct cp32_app_services *s)
{
  struct cp32_sigaction action={action_handler,CP32_SIGTERM_MASK|CP32_SIGSET(CP32_SIGUSR1)|CP32_SIGKILL_MASK,CP32_SA_NODEFER},old;
  int pid;
  action_pid=s->getpid();
  if(cp32_sigaction(CP32_SIGUSR1,&action,&old) || old.handler ||
     cp32_sigaction(CP32_SIGUSR1,0,&old) || old.handler!=action_handler ||
     old.mask!=(action.mask&~CP32_SIGKILL_MASK) || old.flags!=CP32_SA_NODEFER)return 1;
  if(cp32_kill(action_pid,CP32_SIGUSR1) || action_calls!=2 || action_error)return 2;
  action.mask=0;action.flags=CP32_SA_RESETHAND;
  if(cp32_sigaction(CP32_SIGUSR2,&action,0))return 3;
  pid=cp32_fork();if(pid<0)return 4;
  if(!pid) {
    action_pid=s->getpid();
    if(cp32_kill(action_pid,CP32_SIGUSR2) || action_calls!=3 || action_error)return 5;
    cp32_kill(action_pid,CP32_SIGUSR2);return 6;
  }
  if(collect(pid,CP32_SIGUSR2) || cp32_sigaction(CP32_SIGUSR2,0,&old) ||
     old.handler!=action_handler || old.flags!=CP32_SA_RESETHAND)return 7;
  return cp32_write(1,"Sigaction masks and flags OK\n",29)==29 ? 0:8;
}
static volatile unsigned alarm_deliveries;
static void count_alarm(int sig)
{
  if(sig==CP32_SIGALRM)alarm_deliveries++;
}
static int alarm_test(void)
{
  unsigned blocked=CP32_SIGSET(CP32_SIGALRM),saved,remaining;
  int pid;
  if(cp32_sigprocmask(CP32_SIG_BLOCK,&blocked,&saved) ||
     cp32_signal_handler(CP32_SIGALRM,count_alarm)<0 || cp32_alarm(30))return 1;
  pid=cp32_fork();
  if(pid<0)return 2;
  if(!pid)return cp32_alarm(0)==0 ? 0:3;
  if(collect(pid,0))return 4;
  remaining=cp32_alarm(1);
  if(!remaining || remaining>30)return 5;
  /* Blocking first also covers an expiry between arming and waiting. */
  saved&=~blocked;
  if(cp32_sigsuspend(&saved)!=-1 || cp32_errno!=CP32_EINTR ||
     alarm_deliveries!=1 || cp32_alarm(0))return 6;
  return cp32_write(1,"Alarm delivery OK\n",18)==18 ? 0:7;
}
/* The initial signal is already pending. The first handler runs under the
 * temporary mask, then explicitly waits for a different signal in a nested
 * handler. Each return must restore the mask of the right interrupted call. */
static int suspend_pid;
static volatile unsigned suspend_outer,suspend_inner,suspend_resumed;
static void suspend_handler(int sig)
{
  unsigned mask,inner=CP32_SIGSET(CP32_SIGHUP);
  if(cp32_sigprocmask(CP32_SIG_SETMASK,0,&mask))return;
  if(sig==CP32_SIGUSR2) {suspend_inner=mask;return;}
  suspend_outer=mask;
  if(cp32_kill(suspend_pid,CP32_SIGUSR2) ||
     cp32_sigsuspend(&inner)!=-1 || cp32_errno!=CP32_EINTR)return;
  if(!cp32_sigprocmask(CP32_SIG_SETMASK,0,&mask))suspend_resumed=mask;
}

static int suspend_test(const struct cp32_app_services *s)
{
  unsigned usr1=CP32_SIGSET(CP32_SIGUSR1),usr2=CP32_SIGSET(CP32_SIGUSR2);
  unsigned original=usr1|usr2|CP32_SIGTERM_MASK,temporary=usr2|CP32_SIGKILL_MASK,restored,pending;
  suspend_pid=s->getpid();
  if(cp32_signal_handler(CP32_SIGUSR1,suspend_handler)<0 ||
     cp32_signal_handler(CP32_SIGUSR2,suspend_handler)<0 ||
     cp32_sigprocmask(CP32_SIG_SETMASK,&original,0) ||
     cp32_kill(suspend_pid,CP32_SIGUSR1) || cp32_sigpending(&pending) || pending!=usr1)return 1;
  if(cp32_sigsuspend(&temporary)!=-1 || cp32_errno!=CP32_EINTR ||
     cp32_sigprocmask(CP32_SIG_SETMASK,0,&restored) || cp32_sigpending(&pending))return 2;
  if(suspend_outer!=(usr1|usr2) || suspend_inner!=(CP32_SIGSET(CP32_SIGHUP)|usr2) ||
     suspend_resumed!=suspend_outer || restored!=original || pending)return 3;
  return cp32_write(1,"Sigsuspend masks OK\n",20)==20 ? 0:4;
}
static int pause_test(const struct cp32_app_services *s)
{
  unsigned blocked=CP32_SIGSET(CP32_SIGTERM),pending;
  int parent=s->getpid(),pid,woke;
  if(handlers() || cp32_signal(CP32_SIGHUP,CP32_SIG_IGN)<0 ||
     cp32_sigprocmask(CP32_SIG_BLOCK,&blocked,0))return 1;
  pid=cp32_fork();
  if(pid<0)return 2;
  if(!pid) {
    if(cp32_kill(parent,CP32_SIGHUP) || cp32_kill(parent,CP32_SIGTERM))return 3;
    /* Repeat SIGUSR1 until acknowledged, including if one arrived before pause. */
    return signal_sender(s,parent);
  }
  woke=cp32_pause()==-1 && cp32_errno==CP32_EINTR && received &&
       !cp32_sigpending(&pending) && (pending&blocked) && !(pending&CP32_SIGSET(CP32_SIGHUP));
  if(cp32_kill(pid,CP32_SIGUSR2) || collect(pid,0))return 4;
  if(!woke)return 5;
  return cp32_write(1,"Pause EINTR OK\n",15)==15 ? 0:6;
}
static int signal_test(const struct cp32_app_services *s)
{
  unsigned mask=CP32_SIGSET(CP32_SIGUSR1),pending,previous;
  int pid,status,parent=s->getpid();char byte;
  volatile unsigned canary=0x12345678U;
  if(handlers() || cp32_sigprocmask(CP32_SIG_BLOCK,&mask,&previous))return 222;
  if(cp32_kill(parent,CP32_SIGUSR1) || cp32_kill(parent,CP32_SIGUSR1) ||
     received || cp32_sigpending(&pending) || !(pending&mask))return 223;
  if(cp32_sigprocmask(CP32_SIG_UNBLOCK,&mask,0) || received!=1 || canary!=0x12345678U)return 224;
  if(cp32_signal(CP32_SIGUSR1,CP32_SIG_IGN)<0 || cp32_kill(parent,CP32_SIGUSR1) ||
     cp32_sigpending(&pending) || (pending&mask) || received!=1 ||
     cp32_signal_handler(CP32_SIGUSR1,receive_signal)<0)return 225;
  if(cp32_signal(CP32_SIGKILL,CP32_SIG_IGN)!=-1 || cp32_errno!=CP32_EINVAL)return 226;
  /* Child keeps signaling until acknowledgement, avoiding a read/kill race. */
  pid=cp32_fork();if(pid<0)return 227;if(!pid)return signal_sender(s,parent);
  if(cp32_read(0,&byte,1)!=-1 || cp32_errno!=CP32_EINTR)return 228;
  if(cp32_kill(pid,CP32_SIGUSR2) || collect(pid,0))return 229;
  pid=cp32_fork();if(pid<0)return 230;if(!pid)return signal_sender(s,parent);
  if(cp32_waitpid(pid,&status,0)!=-1 || cp32_errno!=CP32_EINTR)return 231;
  if(cp32_kill(pid,CP32_SIGUSR2) || collect(pid,0) || canary!=0x12345678U)return 232;
  return cp32_write(1,"Async signals OK\n",17)==17 ? 0:233;
}
static int orphan_test(const struct cp32_app_services *s)
{
  int root=s->getpid(),pid,grandchild,ppid;unsigned spins=0;
  if(handlers())return 234;
  pid=cp32_fork();if(pid<0)return 235;
  if(!pid) {
    grandchild=cp32_fork();if(grandchild<0)s->exit(1);
    if(grandchild)s->exit(3);
    do {ppid=s->getppid();if(++spins>10000)s->exit(2);} while(ppid!=1);
    if(cp32_kill(root,CP32_SIGUSR1))s->exit(4);
    s->exit(9);
  }
  if(collect(pid,3<<8) || wait_signal(&received))return 236;
  if(cp32_waitpid(-1,0,CP32_WNOHANG)!=-1 || cp32_errno!=CP32_ECHILD)return 237;
  return cp32_write(1,"INIT adoption OK\n",17)==17 ? 0:238;
}
static char *decimal(char *text,unsigned value)
{
  unsigned count=0,i;char reverse[12];
  do {reverse[count++]='0'+value%10U;value/=10U;} while(value);
  for(i=0;i<count;i++)text[i]=reverse[count-i-1];
  text[count]=0;
  return text+count;
}
static int setid_storage(void)
{
  struct cp32_app_stat st;
  int fd;
  if(cp32_umask(0027)<0 || cp32_mkdir("mine",0777) || cp32_stat("mine",&st) ||
     st.uid!=257 || st.gid!=513 || st.mode!=0040750)return 9;
  fd=cp32_open_flags("mine/file",CP32_O_RDWR|CP32_O_CREAT|CP32_O_EXCL,0666);
  if(fd<0 || cp32_fstat(fd,&st) || st.uid!=257 || st.gid!=513 || st.mode!=0100640 ||
     cp32_write(fd,"x",1)!=1 || cp32_fchmod(fd,0400) || cp32_close(fd))return 10;
  if(cp32_open_flags("mine/file",CP32_O_WRONLY,0)!=-1 || cp32_errno!=CP32_EACCES ||
     cp32_unlink("mine/file") || cp32_rmdir("mine"))return 11;
  /* Both targets are isolated fixtures belonging to the parent. */
  if(cp32_chmod("guard",0600)!=-1 || cp32_errno!=CP32_EPERM ||
     cp32_mkdir("guard/no",0700)!=-1 || cp32_errno!=CP32_EACCES)return 12;
  return 0;
}
static int missing_or_removed(int result)
{ return !result || cp32_errno==CP32_ENOENT; }
static int setid_test(const struct cp32_app_services *s)
{
  char base[24]="/sid-";
  int parent=s->getpid(),group=cp32_getpgrp(),child,old,created,entered=0,result=0,status;
  unsigned now;
  if(parent<1 || group<=1 || cp32_getuid() || cp32_geteuid() || cp32_getgid() || cp32_getegid())return 1;
  decimal(base+5,(unsigned)parent);
  old=cp32_umask(0);if(old<0)return 2;
  created=cp32_mkdir(base,0777)==0;
  if(!created && cp32_errno!=CP32_EROFS)result=2; /* An existing name belongs to an earlier caller. */
  if(cp32_umask((unsigned)old)<0)result=2;
  if(result)goto cleanup;
  if(created) {
    if(cp32_chdir(base)){result=2;goto cleanup;}
    entered=1;
    if(cp32_mkdir("guard",0700)){result=2;goto cleanup;}
  }
  child=cp32_fork();if(child<0){result=2;goto cleanup;}
  if(!child) {
    if(cp32_setsid()<0 || cp32_setgid(513) || cp32_setuid(257))return 3;
    if(cp32_getuid()!=257 || cp32_geteuid()!=257 || cp32_getgid()!=513 || cp32_getegid()!=513)return 4;
    if(cp32_setuid(0)!=-1 || cp32_errno!=CP32_EPERM ||
       cp32_setgid(0)!=-1 || cp32_errno!=CP32_EPERM)return 5;
    if(cp32_kill(parent,0)!=-1 || cp32_errno!=CP32_EPERM ||
       cp32_kill(-group,0)!=-1 || cp32_errno!=CP32_EPERM)return 6;
    if(cp32_time(&now) || cp32_stime(now)!=-1 || cp32_errno!=CP32_EPERM)return 7;
    if(created)return setid_storage();
    if(cp32_mkdir(base,0700)!=-1 || (cp32_errno!=CP32_EROFS && cp32_errno!=CP32_EACCES))return 8;
    return 0;
  }
  do {old=cp32_waitpid(child,&status,0);} while(old<0 && cp32_errno==CP32_EINTR);
  if(old!=child || (status&255))result=13;
  else result=(unsigned)status>>8;
  if(cp32_getuid() || cp32_geteuid() || cp32_getgid() || cp32_getegid())result=14;
cleanup:
  if(entered) {
    if(!missing_or_removed(cp32_unlink("mine/file")))result=15;
    if(!missing_or_removed(cp32_rmdir("mine")))result=15;
    if(!missing_or_removed(cp32_rmdir("guard/no")))result=15;
    if(!missing_or_removed(cp32_rmdir("guard")))result=15;
    if(cp32_chdir("/"))result=15;
  }
  if(created && cp32_rmdir(base))result=15;
  if(result)return result;
  if(created)return cp32_write(1,"Set IDs OK (writable)\n",22)==22 ? 0:16;
  return cp32_write(1,"Set IDs OK (read-only)\n",23)==23 ? 0:16;
}
/* Read-only check on either medium. Only the forked child changes anchors. */
/* Keep the open description until all cleanup is finished, so inode numbers
 * cannot be reused under the identity check for this exclusive scratch name. */
static int unlink_reboot_file(int fd,const char *name)
{
  struct cp32_app_stat held,at_name;
  if(cp32_fstat(fd,&held) || cp32_stat(name,&at_name) || held.inode!=at_name.inode)return -1;
  return cp32_unlink(name);
}
static int reboot_orphan(void)
{
  static const char name[]="/.cp32-reboot",data[]="reboot probe\n";
  struct cp32_app_stat held;
  int fd,linked=1;
  if(cp32_geteuid()!=0)goto failed;
  fd=cp32_open_flags(name,CP32_O_RDWR|CP32_O_CREAT|CP32_O_EXCL,0600);
  if(fd<0) {
    if(cp32_errno==CP32_EROFS)return cp32_write(1,"Orphan reboot read-only\n",24)==24 ? 0:1;
    goto failed;
  }
  if(cp32_write(fd,data,sizeof(data)-1)==sizeof(data)-1 && !unlink_reboot_file(fd,name)) {
    linked=0;
    if(!cp32_fstat(fd,&held) && !held.links && held.size==sizeof(data)-1 &&
       cp32_write(1,"Orphan reboot requested\n",24)==24)cp32_reboot(CP32_RBT_REBOOT);
  }
  if(linked)unlink_reboot_file(fd,name);
  cp32_close(fd);
failed:
  cp32_write(1,"Orphan reboot failed\n",21);return 1;
}
static int reboot_check(void)
{
  int pid;
  if(cp32_reboot(0)!=-1 || cp32_errno!=CP32_EINVAL)return 1;
  pid=cp32_fork();if(pid<0)return 2;
  if(!pid) {
    if(cp32_setuid(257) || cp32_reboot(0)!=-1 || cp32_errno!=CP32_EPERM)return 3;
    return 0;
  }
  if(collect(pid,0))return 4;
  return cp32_write(1,"Reboot checks OK\n",17)==17 ? 0:5;
}
static int chroot_test(void)
{
  struct cp32_app_stat volume,boot,seen;
  char cwd[4];int fd,pid;
  if(cp32_stat("/",&volume) || cp32_stat("/boot",&boot) || volume.inode==boot.inode)return 1;
  pid=cp32_fork();if(pid<0)return 2;
  if(!pid) {
    if(cp32_chdir("/") || (fd=cp32_opendir("/"))<0 || cp32_chroot("/boot"))return 3;
    if(cp32_stat("/..",&seen) || seen.inode!=boot.inode || cp32_stat(".",&seen) || seen.inode!=volume.inode)return 4;
    if(cp32_getcwd(cwd,sizeof(cwd)) || cp32_errno!=CP32_ENOENT ||
       cp32_fstat(fd,&seen) || seen.inode!=volume.inode || cp32_close(fd))return 5;
    if(cp32_chdir("/") || cp32_chdir("..") || !cp32_getcwd(cwd,sizeof(cwd)) || !same_string(cwd,"/"))return 6;
    if(cp32_setuid(257) || cp32_chroot("/")!=-1 || cp32_errno!=CP32_EPERM)return 7;
    return 0;
  }
  if(collect(pid,0) || cp32_stat("/",&seen) || seen.inode!=volume.inode ||
     cp32_stat("/boot",&seen) || seen.inode!=boot.inode)return 8;
  return cp32_write(1,"Chroot OK\n",10)==10 ? 0:9;
}
static int print_ids(void)
{
  const char *names[]={"uid="," euid="," gid="," egid="};
  int ids[]={cp32_getuid(),cp32_geteuid(),cp32_getgid(),cp32_getegid()};
  char line[64],*out=line;
  unsigned i;
  for(i=0;i<4;i++) {
    const char *name=names[i];
    if(ids[i]<0)return 1;
    while(*name)*out++=*name++;
    out=decimal(out,(unsigned)ids[i]);
  }
  *out++='\n';
  return cp32_write(1,line,(unsigned)(out-line))==out-line ? 0:1;
}
static int number(const char *text)
{
  unsigned value=0,digit;
  if(!*text)return -1;
  while(*text) {
    digit=(unsigned char)*text++-'0';
    if(digit>9 || value>(30000U-digit)/10U)return -1;
    value=value*10+digit;
  }
  return (int)value;
}
static int exec_child(const struct cp32_app_services *s,char **argv)
{
  int fd=number(argv[2]),pid=number(argv[3]),parent=number(argv[4]);char a,b;
  if(fd<3 || fd>6 || pid!=s->getpid() || parent!=s->getppid() ||
     cp32_kill(parent,0) || cp32_lseek(fd,0,1)!=2 ||
     cp32_pread(fd,&a,1,2)!=1 || cp32_read(fd,&b,1)!=1 || a!=b ||
     cp32_signal(CP32_SIGUSR1,CP32_SIG_DFL)!=CP32_SIG_DFL ||
     cp32_signal(CP32_SIGUSR2,CP32_SIG_IGN)!=CP32_SIG_IGN ||
     cp32_close(fd) || cp32_kill(parent,CP32_SIGUSR1))return 249;
  return 0;
}
static int io_exec_test(const struct cp32_app_services *s)
{
  char original[64],buffer[64],cwd[16],fdtext[12],pidtext[12],parenttext[12];
  const char *args[]={"hello","--exec-child",fdtext,pidtext,parenttext,0};
  volatile unsigned canary=0x1a2b3c4dU;
  int fd,pid,parent=s->getpid();unsigned round,i;
  if(handlers() || cp32_chdir("/") || (fd=cp32_open("/boot/hello"))<3 ||
     cp32_pread(fd,original,64,0)!=64 || cp32_read(fd,buffer,1)!=1)return 239;
  pid=cp32_fork();if(pid<0)return 240;
  if(!pid) {
    canary=0x5e6f7081U;
    if(cp32_chdir("/boot") || cp32_read(fd,buffer,1)!=1 ||
       cp32_lseek(fd,0,1)!=2)s->exit(241);
  }
  /* Both processes issue transfers through the same open file description.
   * Their fixed-address request/output buffers contain different canaries. */
  for(round=0;round<16;round++) {
    for(i=0;i<64;i++)buffer[i]=(char)(pid ? 0x55:0xaa);
    if(cp32_pread(fd,buffer,64,0)!=64)return 242;
    for(i=0;i<64;i++)if(buffer[i]!=original[i])return 243;
    burn(50000);
  }
  if(!pid) {
    decimal(fdtext,(unsigned)fd);decimal(pidtext,(unsigned)s->getpid());
    decimal(parenttext,(unsigned)parent);
    if(canary!=0x5e6f7081U || !cp32_getcwd(cwd,sizeof(cwd)) || cwd[1]!='b' ||
       cp32_execv("/boot/.cp32-noexec",args)!=-1 || cp32_errno!=CP32_ENOENT)return 244;
    if(cp32_signal(CP32_SIGUSR2,CP32_SIG_IGN)<0)return 245;
    cp32_execv("/boot/hello",args);return 246;
  }
  if(collect(pid,0) || !received || canary!=0x1a2b3c4dU ||
     !cp32_getcwd(cwd,sizeof(cwd)) || cwd[0]!='/' || cwd[1] ||
     cp32_lseek(fd,0,1)!=3 || cp32_close(fd))return 247;
  return cp32_write(1,"Concurrent I/O exec OK\n",23)==23 ? 0:248;
}
static int execenv_test(unsigned argc,char **argv,char **envp)
{
  const char *path="/boot/hello";
  const char *first[]={"custom-name","--env-custom","",0};
  const char *second[]={"hello","--env-empty",0};
  char mutable[]="ITEM=second";
  const char *input[]={"ITEM=first","",mutable,0};
  if(argc==3) {
    if(!same_string(argv[0],"custom-name") || *argv[2] || !envp ||
       !envp[0] || !same_string(envp[0],"ITEM=first") || !envp[1] || *envp[1] ||
       !envp[2] || !same_string(envp[2],mutable) || envp[3])return 3;
    cp32_execve(path,second,0);
    return 4;
  }
  if(option(argc,argv,"--env-empty")) {
    if(!envp || envp[0])return 5;
    return cp32_write(1,"Execve environment OK\n",22)==22 ? 0:6;
  }
  if(cp32_execve("/boot/.cp32-noexec",first,input)!=-1 || cp32_errno!=CP32_ENOENT)return 1;
  cp32_execve(path,first,input);
  return 2;
}

int app_main(unsigned argc,char **argv,char **envp,const struct cp32_app_services *s)
{
  unsigned i,n;
  if(!s || s->version<1 || s->version>37 || !s->write || !s->exit || started)return 1;
  started=1;
  if(option(argc,argv,"--t"))return CP32_HELLO_TEST_REQUEST;
  if(option(argc,argv,"--process") || option(argc,argv,"--signals") || option(argc,argv,"--orphan") ||
     option(argc,argv,"--io-exec") || (argc==5 && option(2,argv,"--exec-child"))) {
    if(s->version<37 || !s->getpid || !s->getppid || cp32_io_init(s))return 90;
    if(option(argc,argv,"--process"))return process_test(s);
    if(option(argc,argv,"--signals"))return signal_test(s);
    if(option(argc,argv,"--io-exec"))return io_exec_test(s);
    if(argc==5)return exec_child(s,argv);
    return orphan_test(s);
  }
  if(option(argc,argv,"--setexec"))return cp32_io_init(s) ? 1:setexec_test();
  if(option(argc,argv,"--setexec-child"))return cp32_io_init(s) ? 1:setexec_child();
  if(option(argc,argv,"--dup-line"))return cp32_io_init(s) ? 1:stdfd_line();
  if(option(argc,argv,"--stdfd"))return cp32_io_init(s) ? 1:stdfd_test();
  if(option(argc,argv,"--stdfd-child"))return cp32_io_init(s) ? 1:stdfd_after_exec();
  if(option(argc,argv,"--tty"))return cp32_io_init(s) ? 1:terminal_test();
  if(option(argc,argv,"--meta"))return cp32_io_init(s) ? 1:metadata_test();
  if(option(argc,argv,"--ns"))return cp32_io_init(s) ? 1:namespace_test();
  if(option(argc,argv,"--reboot-check"))return cp32_io_init(s) ? 1:reboot_check();
  if(option(argc,argv,"--reboot-orphan"))return cp32_io_init(s) ? 1:reboot_orphan();
  if(option(argc,argv,"--reboot-now")) {
    if(cp32_io_init(s) || cp32_geteuid()!=0)return 1;
    if(cp32_write(1,"Reboot requested\n",17)!=17)return 2;
    cp32_reboot(CP32_RBT_REBOOT);return 3;
  }
  if(option(argc,argv,"--chroot"))return cp32_io_init(s) ? 1:chroot_test();
  if(option(argc,argv,"--perm"))return cp32_io_init(s) ? 1:permissions_test();
  if(option(argc,argv,"--access"))return cp32_io_init(s) ? 1:access_test();
  if(option(argc,argv,"--action")) {
    if(s->version<37 || !s->getpid || cp32_io_init(s))return 1;
    return sigaction_test(s);
  }
  if(option(argc,argv,"--alarm"))return cp32_io_init(s) ? 1:alarm_test();
  if(option(argc,argv,"--suspend")) {
    if(s->version<37 || !s->getpid || cp32_io_init(s))return 1;
    return suspend_test(s);
  }
  if(option(argc,argv,"--pause")) {
    if(s->version<37 || !s->getpid || cp32_io_init(s))return 1;
    return pause_test(s);
  }
  if(option(argc,argv,"--setid")) {
    if(s->version<37 || !s->getpid || cp32_io_init(s))return 1;
    return setid_test(s);
  }
  if(option(argc,argv,"--ids"))return cp32_io_init(s) ? 1:print_ids();
  if(option(argc,argv,"--brk")) {
    if(s->version<37 || !s->sbrk || cp32_io_init(s))return 1;
    return break_test(s);
  }
  if(option(argc,argv,"--execenv") || option(argc,argv,"--env-empty") ||
     (argc==3 && same_string(argv[1],"--env-custom"))) {
    if(cp32_io_init(s))return 1;
    return execenv_test(argc,argv,envp);
  }
  if(option(argc,argv,"--line")) {
    char line[16];int count;
    if(cp32_io_init(s) || cp32_write(1,"Line: ",6)!=6) return 1;
    do {
      count=cp32_readline(line,sizeof(line));
      if(count<0) return 1;
      if(cp32_write(1,line,(unsigned)count)!=count) return 1;
    } while(count && line[count-1]!='\n');
    return 0;
  }
  if(argc==2 && argv[1][0]=='-' && argv[1][1]=='-' &&
     argv[1][2]=='p' &&
     ((argv[1][3]=='i' && argv[1][4]=='d' && !argv[1][5]) ||
      (argv[1][3]=='p' && argv[1][4]=='i' && argv[1][5]=='d' && !argv[1][6]))) {
    char text[12]; unsigned value,pos=sizeof(text);
    int pid,parent=argv[1][3]=='p';
    if(parent) {
      if(s->version<3 || !s->getppid || (pid=s->getppid())<=0) return 1;
    } else if(s->version<2 || !s->getpid || (pid=s->getpid())<=0) return 1;
    value=(unsigned)pid; text[--pos]='\n';
    do { text[--pos]='0'+value%10; value/=10; } while(value);
    if(s->write(parent ? "PPID=" : "PID=",parent ? 5 : 4)!=(parent ? 5 : 4) ||
       s->write(text+pos,sizeof(text)-pos)!=(int)(sizeof(text)-pos)) return 1;
    return 0;
  }
  /* Exercise explicit exit, independently of crt0's main-return path.
   * Bound decimal parsing without depending on a hosted libc. */
  if(argc>1 && argv[1][0]=='-' && argv[1][1]=='-' &&
     argv[1][2]=='e' && argv[1][3]=='x' && argv[1][4]=='i' &&
     argv[1][5]=='t' && argv[1][6]==0) {
    unsigned value=0;
    if(argc!=3 || !argv[2][0]) goto usage;
    for(n=0;argv[2][n];n++) {
      unsigned digit=(unsigned char)argv[2][n]-'0';
      if(digit>9 || value>(65535U-digit)/10U) goto usage;
      value=value*10+digit;
    }
    s->exit((int)value);
    return 1; /* A broken service must not fall through to the greeting. */
  }
  if(option(argc,argv,"--env")) {
    for(i=0;envp && envp[i];i++) {
      for(n=0;envp[i][n];n++) {}
      if(s->write(envp[i],n)!=(int)n || s->write("\n",1)!=1) return 1;
    }
    return 0;
  }
  if(s->write(greeting,sizeof(greeting)-1)!=(int)(sizeof(greeting)-1)) return 1;
  for(i=1;i<argc;i++) {
    for(n=0;argv[i][n];n++) {}
    if(s->write("arg: ",5)!=5 || s->write(argv[i],n)!=(int)n ||
       s->write("\n",1)!=1) return 1;
  }
  return 0;
usage:
  s->write("Usage: hello --exit 0..65535\n",
           sizeof("Usage: hello --exit 0..65535\n")-1);
  return 2;
}
