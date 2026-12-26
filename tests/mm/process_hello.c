/* Retired device checks retained exclusively for host regression tests. */
#include "../../src/apps/hello/abi.h"
#include "../../src/apps/lib/io.h"
static const char greeting[]="Hello from a CP32 application!\n";
/* Keep BSS in the fixture so the eventual loader must zero it. */
static volatile unsigned started;
static __attribute__((noinline)) int option(unsigned argc,char **argv,const char *name)
{
  unsigned i=0;
  if(argc!=2) return 0;
  while(name[i] && name[i]==argv[1][i]) i++;
  return !name[i] && !argv[1][i];
}
/* Current process-lifecycle acceptance checks. */
static int fork_test(const struct cp32_app_services *s,int exec_child)
{
  volatile unsigned local=17;
  unsigned original=s->getpid();
  unsigned *memory=(unsigned *)s->sbrk(16);
  int fd,pid,status=-1;char expected[2],value,cwd[8];
  if(memory==(void *)-1)return 91;
  *memory=23;
  if(chdir("/"))return 104;umask(0022);
  fd=open("/boot/hello");
  if(fd<0 || pread(fd,expected,2,0)!=2)return 92;
  pid=fork();
  if(pid<0)return 93;
  if(!pid) {
    if(s->getpid()==(int)original || s->getppid()!=(int)original ||
       read(fd,&value,1)!=1 || value!=expected[0])s->exit(94);
    if(close(fd) || chdir("/boot") || umask(0077)!=0022)s->exit(105);
    local=99;*memory=77;started=88;
    if(exec_child) {
      const char *args[]={"echo","Fork exec child",0};
      execv("/boot/echo",args);s->exit(96);
    }
    s->exit(7);
  }
  if(!getcwd(cwd,sizeof(cwd)) || cwd[0]!='/' || cwd[1] || umask(0022)!=0022)return 106;
  if(s->getpid()!=(int)original || local!=17 || *memory!=23 || started!=1)return 97;
  if(waitpid(pid+1,&status,0)!=-1 || cp32_errno!=10)return 98;
  if(waitpid(pid,&status,0)!=pid || status!=(exec_child ? 0:7<<8))return 99;
  if(waitpid(-1,&status,0)!=-1 || cp32_errno!=10)return 100;
  if(read(fd,&value,1)!=1 || value!=expected[1] || close(fd))return 101;
  if(s->sbrk(-16)==(void *)-1)return 102;
  return write(1,"Fork memory/file/wait OK\n",25)==25 ? 0:103;
}
/* Several exited children remain independently collectable. Short command
 * for the Cardputer keyboard; run twice to check parent-exit cleanup. */
static int wait_test(const struct cp32_app_services *s)
{
  int pids[8],i,pid,status;unsigned seen=0;
  for(i=0;i<8;i++) {
    pid=fork();if(pid<0)return 107;
    if(!pid)s->exit(i+1);
    pids[i]=pid;
  }
  if(fork()!=-1 || cp32_errno!=11)return 108;
  if(waitpid(pids[3],&status,WNOHANG)!=pids[3] || status!=(4<<8))return 109;
  pid=fork();if(pid<0)return 110;if(!pid)s->exit(42);
  if(waitpid(pid,&status,0)!=pid || status!=(42<<8))return 111;
  for(i=0;i<7;i++) {
    int j;
    pid=wait(&status);
    for(j=0;j<8 && pids[j]!=pid;j++){}
    if(j==8 || j==3 || (seen&(1U<<j)) || status!=((j+1)<<8))return 112;
    seen|=1U<<j;
  }
  if(wait(0)!=-1 || cp32_errno!=10)return 113;
  /* Leave one status behind: parent exit must discard it. */
  pid=fork();if(pid<0)return 114;if(!pid)s->exit(0);
  return write(1,"Wait children OK\n",17)==17 ? 0:115;
}
/* Exhaust backing images, exchange the deepest live pair, then unwind every
 * private continuation. Repeat to verify that released resources are reusable. */
static __attribute__((noinline)) int depth_test(const struct cp32_app_services *s)
{
  int round,first=0;
  if(s->version<35 || io_init(s))return 90;
  for(round=0;round<2;round++) {
    volatile int level=0;
    int owner=s->getpid(),pid,status,reaped,deepest;
    for(;;) {
      pid=fork();
      if(!pid){level++;owner=s->getpid();continue;}
      if(pid<0) {
        if(level<3 || (cp32_errno!=11 && cp32_errno!=12))s->exit(222);
        if(yield())s->exit(223);
        s->exit(level);
      }
      if(s->getpid()!=owner)return 224;
      status=-1;reaped=waitpid(pid,&status,WNOHANG);
      if(!reaped) {
        if(status!=-1)return 225;
        reaped=wait(&status);
      }
      if(reaped!=pid || !WIFEXITED(status))return 226;
      deepest=WEXITSTATUS(status);
      if(deepest<=level || deepest>32)return 227;
      if(level)s->exit(deepest);
      if(round && deepest!=first)return 228;
      first=deepest;break;
    }
  }
  return write(1,"Fork depth OK\n",14)==14 ? 0:229;
}
static __attribute__((noinline)) int tree_test(const struct cp32_app_services *s,int depth)
{
  volatile int local=depth;
  int pid=fork(),status;
  if(pid<0)return 116;
  if(!pid) {
    int group=setsid();
    if(group<=0)s->exit(119);
    local=99;
    if(depth<2 && tree_test(s,depth+1))s->exit(118);
    s->exit(9);
  }
  if(waitpid(0,&status,WNOHANG)!=-1 || cp32_errno!=10)return 120;
  return local!=depth || waitpid(-pid,&status,0)!=pid || status!=(9<<8);
}
/* Exercise actual tick charging and child accumulation, without a long command.
 * Bound the CPU-work check by uptime so a broken counter reports an error. */
static int times_test(const struct cp32_app_services *s)
{
  struct cp32_app_times before,after,now;
  volatile unsigned work=0;
  int pid,status;unsigned i;
  if(times(0)!=-1 || cp32_errno!=EFAULT || times(&before))return 121;
  pid=fork();if(pid<0)return 122;
  if(!pid) {
    if(times(&before) || before.children_user || before.children_system)s->exit(123);
    do {
      for(i=0;i<100000;i++)work+=i;
      if(times(&now))s->exit(124);
      if(now.uptime-before.uptime>3*CLK_TCK)s->exit(125);
    } while(now.user-before.user<2);
    s->exit(0);
  }
  if(times(&after) || after.children_user-before.children_user<2)return 126;
  if(waitpid(pid,&status,0)!=pid || status)return 127;
  if(times(&now) || now.children_user!=after.children_user ||
     now.children_system!=after.children_system)return 128;
  return write(1,"Times OK (60 Hz)\n",17)==17 ? 0:129;
}
/* Intentional hardware faults, isolated in child processes by --fault.
 * --crash exercises the foreground shell's terminal-status path directly. */
static __attribute__((noreturn,noinline)) void trigger_fault(int kind)
{
#if defined(__XTENSA__)
  if(kind==0)__asm__ volatile("ill");
  else if(kind==1)__asm__ volatile("movi a2,0\n\tl32i a2,a2,0" ::: "a2","memory");
  else if(kind==2)__asm__ volatile("movi a2,0\n\ts32i a2,a2,0" ::: "a2","memory");
  else __asm__ volatile("movi a1,0\n\till" ::: "memory");
  __builtin_unreachable();
#else
  (void)kind;__builtin_trap();
#endif
}
static int fault_test(const struct cp32_app_services *s)
{
  volatile unsigned local=77;
  int fd,pid,status,i;char byte;
  fd=open("/boot/hello");if(fd<0)return 130;
  for(i=0;i<4;i++) {
    pid=fork();if(pid<0)return 131;
    if(!pid) {
      if(read(fd,&byte,1)!=1 || open("/boot/hello")<0)s->exit(132);
      local=99;started=88;trigger_fault(i);
    }
    if(waitpid(pid,&status,0)!=pid || !WIFSIGNALED(status) ||
       WTERMSIG(status)!=((i==1 || i==2) ? SIGSEGV:SIGILL))return 133;
    if(local!=77 || started!=1 || lseek(fd,0,1)!=i+1)return 134;
  }
  if(close(fd))return 135;
  return write(1,"Fault recovery OK\n",18)==18 ? 0:136;
}
static int yield_test(const struct cp32_app_services *s,int mode)
{
  volatile unsigned local=17;
  unsigned *memory=(unsigned *)s->sbrk(16),original=s->getpid();
  int fd,pid,status=123;char byte,cwd[16];
  if(memory==(void *)-1 || chdir("/"))return 140;
  *memory=23;umask(0022);fd=open("/boot/hello");if(fd<0)return 141;
  pid=fork();if(pid<0)return 142;
  if(!pid) {
    local=99;*memory=77;started=88;
    if(chdir("/boot") || setsid()!=s->getpid() || read(fd,&byte,1)!=1)s->exit(143);
    if(yield() || local!=99 || *memory!=77 || started!=88 ||
       s->sbrk(0)!=(void *)(memory+4) || s->getppid()!=(int)original)s->exit(144);
    if(!getcwd(cwd,sizeof(cwd)) || cwd[0]!='/' || cwd[1]!='b' ||
       getpgrp()!=s->getpid() || read(fd,&byte,1)!=1)s->exit(145);
    if(yield() || yield())s->exit(146);
    s->exit(7);
  }
  if(waitpid(pid,&status,WNOHANG)!=0 || status!=123)return 147;
  if(mode==1){write(1,"Yield exit OK\n",14);return 0;}
  if(mode==2){const char *args[]={"echo","Yield exec parent",0};execv("/boot/echo",args);return 148;}
  if(fork()!=-1 || cp32_errno!=11 || local!=17 || *memory!=23 || started!=1)return 149;
  if(s->sbrk(16)==(void *)-1 || yield())return 150;
  if(local!=17 || *memory!=23 || started!=1 || lseek(fd,0,1)!=2 ||
     !getcwd(cwd,sizeof(cwd)) || cwd[0]!='/' || cwd[1])return 151;
  if(waitpid(pid,&status,0)!=pid || status!=(7<<8) || close(fd) ||
     s->sbrk(0)!=(void *)(memory+8) || s->sbrk(-32)==(void *)-1)return 152;
  return write(1,"Yield pair OK\n",14)==14 ? 0:153;
}
static __attribute__((noinline)) int mask_test(const struct cp32_app_services *s)
{
    unsigned mask=SIGTERM_MASK|SIGKILL_MASK,old=99,pending;
    int pid,status;
    if(s->version<31 || io_init(s))return 90;
    if(sigprocmask(SIG_BLOCK,&mask,&old) || old)return 169;
    {
      pid=fork();if(pid<0)return 170;
      if(!pid) {
        if(sigprocmask(0,0,&old) || old!=SIGTERM_MASK ||
           sigpending(&pending) || pending)s->exit(171);
        if(yield())s->exit(172);
        if(sigpending(&pending) || pending!=SIGTERM_MASK)s->exit(173);
        mask=SIGTERM_MASK;
        sigprocmask(SIG_UNBLOCK,&mask,0);
        s->exit(177); /* unblocking pending default termination never returns */
      }
      if(kill(pid,SIGTERM) || kill(pid,SIGTERM) ||
         waitpid(pid,&status,WNOHANG)!=0)return 178;
      if(waitpid(pid,&status,0)!=pid || !WIFSIGNALED(status) ||
         WTERMSIG(status)!=SIGTERM)return 180;
    }
    mask=0;if(sigprocmask(SIG_SETMASK,&mask,&old) || old!=SIGTERM_MASK)return 182;
    return write(1,"Signal mask OK\n",15)==15 ? 0:183;
  }
/* A grandchild signals a saved parent image. The root verifies termination
 * instead of allowing the parent's post-fork continuation to run. */
static __attribute__((noinline)) int group_signals_test(const struct cp32_app_services *s)
{
  int round,pid,status,grand,parent;unsigned mask=1U<<(SIGTERM-1),pending;
  if(s->version<34 || io_init(s))return 90;
  if(kill(-2147483647-1,0)!=-1 || cp32_errno!=22 ||
     kill(-9999,0)!=-1 || cp32_errno!=3)return 210;
  if(signal(SIGUSR2,SIG_IGN)<0)return 211;
  for(round=0;round<4;round++) {
    pid=fork();if(pid<0)return 212;
    if(!pid) {
      parent=s->getpid();
      if(setsid()!=parent || signal(SIGUSR2,SIG_DFL)<0)s->exit(213);
      if(round==2 && sigprocmask(SIG_BLOCK,&mask,0))s->exit(214);
      grand=fork();if(grand<0)s->exit(215);
      if(!grand) {
        int sig=round==1 ? SIGUSR1:round==3 ? SIGUSR2:SIGTERM;
        int selector=round==0 ? 0:round==1 ? -parent:round==2 ? parent:-1;
        if(round==1 && setsid()!=s->getpid())s->exit(216);
        if(signal(sig,SIG_IGN)<0 || kill(selector,0) ||
           kill(selector,sig))s->exit(217);
        s->exit(0);
      }
      if(round!=2)s->exit(218); /* unmasked parent must not reach here */
      if(waitpid(grand,&status,0)!=grand || status ||
         sigpending(&pending) || !(pending&mask))s->exit(219);
      sigprocmask(SIG_UNBLOCK,&mask,0);s->exit(220);
    }
    if(waitpid(pid,&status,0)!=pid || !WIFSIGNALED(status) ||
       WTERMSIG(status)!=(round==1 ? SIGUSR1:round==3 ? SIGUSR2:SIGTERM))return 221;
  }
  s->write("Group signals OK\n",17);return 0;
}

static __attribute__((noinline)) int signals_test(const struct cp32_app_services *s)
{
    cp32_sigset_t mask, pending;
    int pid,status;
    if(s->version<33 || io_init(s))return 90;
    if (sigfillset(&mask) || sigismember(&mask,SIGKILL)!=1 ||
        sigdelset(&mask,SIGKILL) || sigismember(&mask,SIGKILL)!=0 ||
        sigemptyset(&mask) || sigaddset(&mask,SIGUSR1) ||
        sigaddset(&mask,SIGUSR2) || sigprocmask(0,&mask,0))return 192;
    pid=fork();if(pid<0)return 193;
    if(!pid) {
      yield();
      if(sigpending(&pending) || pending!=mask || signal(SIGUSR2,SIG_IGN))s->exit(194);
      if(sigpending(&pending) || sigismember(&pending,SIGUSR1)!=1 || sigismember(&pending,SIGUSR2)!=0)s->exit(195);
      sigprocmask(1,&mask,0);s->exit(196);
    }
    if(kill(pid,SIGUSR2) || kill(pid,SIGUSR1) ||
       waitpid(pid,&status,0)!=pid || status!=SIGUSR1)return 197;
    return write(1,"Signal sets OK\n",15)==15 ? 0:199;
  }
int app_main(unsigned argc,char **argv,char **envp,const struct cp32_app_services *s)
{
  unsigned i,n;

  if(!s || (s->version<1 || s->version>36) || !s->write || !s->exit || started) return 1;
  started=1;
  if(option(argc,argv,"--t"))return HELLO_TEST_REQUEST;
  if(option(argc,argv,"--depth"))return depth_test(s);
  if(option(argc,argv,"--groups"))return group_signals_test(s);
  if(option(argc,argv,"--signals"))return signals_test(s);
  if(option(argc,argv,"--igexec")) {
    if(s->version<32 || io_init(s))return 90;
    return signal(15,SIG_IGN)==SIG_IGN && !kill(s->getpid(),15) ? 0:190;
  }
  if(option(argc,argv,"--ignore")) {
    unsigned mask=SIGTERM_MASK,pending;int pid,status;
    if(s->version<32 || io_init(s))return 90;
    if(sigprocmask(0,&mask,0) || kill(s->getpid(),15) ||
       signal(15,SIG_IGN)!=SIG_DFL || sigpending(&pending) || pending)return 184;
    mask=0;if(sigprocmask(2,&mask,0))return 185;
    pid=fork();if(pid<0)return 186;
    if(!pid){const char *args[]={"hello","--igexec",0};
      if(kill(s->getpid(),15))s->exit(187);yield();
      execv("/boot/hello",args);s->exit(191);}
    if(kill(pid,15) || waitpid(pid,&status,WNOHANG)!=0 ||
       waitpid(pid,&status,0)!=pid || status ||
       signal(15,SIG_DFL)!=SIG_IGN)return 188;
    return write(1,"Signal ignore OK\n",17)==17 ? 0:189;
  }
  if(option(argc,argv,"--mask"))return mask_test(s);
  if(option(argc,argv,"--kill")) {
    int pid,status,signal,round,fd;char byte;
    if(s->version<30 || io_init(s))return 90;
    fd=open("/boot/hello");if(fd<0)return 159;
    if(kill(s->getpid(),0) || kill(-2147483647-1,9)!=-1 || cp32_errno!=22)return 160;
    for(round=0;round<3;round++) {
      signal=round==0 ? SIGKILL:SIGTERM;
      pid=fork();if(pid<0)return 161;
      if(!pid) {
        if(read(fd,&byte,1)!=1)s->exit(162);
        if(round==2)kill(s->getpid(),signal);
        else yield();
        s->exit(163); /* successful delivery must never resume the target */
      }
      if(round<2 && (kill(pid,0) || waitpid(pid,&status,WNOHANG)!=0 ||
          kill(pid,signal)))return 164;
      if(kill(pid,0) || waitpid(pid,&status,0)!=pid ||
         !WIFSIGNALED(status) || WTERMSIG(status)!=signal)return 165;
      if(kill(pid,0)!=-1 || cp32_errno!=3 || lseek(fd,0,1)!=round+1)return 166;
    }
    if(close(fd))return 167;
    return write(1,"Kill wait OK\n",13)==13 ? 0:168;
    }
  if(option(argc,argv,"--ytree")) {
    int pid,status=123,r;
    if(s->version<29 || io_init(s))return 90;
    pid=fork();if(pid<0)return 154;
    if(!pid) {
      r=yield_test(s,0);
      if(r)s->exit(r);
      if(yield())s->exit(155);
      s->exit(0);
    }
    if(started!=1 || waitpid(pid,&status,WNOHANG)!=0 || status!=123)return 156;
    if(waitpid(pid,&status,0)!=pid || status)return 157;
    return write(1,"Yield tree OK\n",14)==14 ? 0:158;
  }
  if(option(argc,argv,"--yield") || option(argc,argv,"--yexit") || option(argc,argv,"--yexec")) {
    if(s->version<29 || io_init(s))return 90;
    return yield_test(s,option(argc,argv,"--yexit") ? 1:option(argc,argv,"--yexec") ? 2:0);
  }
  if(option(argc,argv,"--crash"))trigger_fault(0);
  if(option(argc,argv,"--fault")) {
    if(io_init(s))return 90;
    return fault_test(s);
  }
  if(option(argc,argv,"--time")) {
    if(io_init(s))return 90;
    return times_test(s);
  }
  if(option(argc,argv,"--tree")) {
    int r;if(io_init(s))return 90;
    r=tree_test(s,1);if(!r)write(1,"Fork tree OK\n",13);return r;
  }
  if(option(argc,argv,"--wait")) {
    if(s->version<26 || io_init(s))return 90;
    return wait_test(s);
  }
  if(option(argc,argv,"--fork") || option(argc,argv,"--fork-exec")) {
    if(io_init(s))return 90;
    return fork_test(s,option(argc,argv,"--fork-exec"));
  }
  if(option(argc,argv,"--exec") || option(argc,argv,"--exec-fail")) {
    int pid;char a[8];
    const char *next[]={"hello","--exec-child",0};
    if(io_init(s) || !s->getpid || (pid=s->getpid())<=0)return 1;
    if(execv("/missing",next)!=-1 || cp32_errno!=ENOENT || s->getpid()!=pid)return 1;
    if(execv("/boot",next)!=-1 || cp32_errno!=EACCES)return 1;
    if(option(argc,argv,"--exec-fail"))return write(1,"Exec failure recovery OK\n",24)==24 ? 0:1;
    if(open("/boot/hello")!=3 || read(3,a,5)!=5)return 1;
    /* Pass the original PID as an argv string; next image verifies identity. */
    char id[12];unsigned n=0,value=pid,j;
    do {id[n++]='0'+value%10;value/=10;}while(value);
    for(j=0;j<n/2;j++){char c=id[j];id[j]=id[n-1-j];id[n-1-j]=c;}id[n]=0;
    const char *args[]={"hello","--exec-child",id,0};
    execv("/boot/hello",args);return 1;
  }
  if(argc==3 && option(2,argv,"--exec-child")) {
    unsigned pid=0,j;char a[8];
    for(j=0;argv[2][j];j++) {if(argv[2][j]<'0' || argv[2][j]>'9')return 1;pid=pid*10+argv[2][j]-'0';}
    if(io_init(s) || !s->getpid || (unsigned)s->getpid()!=pid ||
       lseek(3,0,1)!=5 || read(3,a,5)!=5 || close(3))return 1;
    return write(1,"Exec PID and file OK\n",20)==20 ? 0:1;
  }
  if(option(argc,argv,"--line")) {
    char line[16];int count;
    if(io_init(s) || write(1,"Line: ",6)!=6) return 1;
    do {
      count=readline(line,sizeof(line));
      if(count<0) return 1;
      if(write(1,line,(unsigned)count)!=count) return 1;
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
