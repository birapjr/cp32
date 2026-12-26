/* Historical bring-up fixture; host tests only, not a shipped application. */
#include "../../src/apps/hello/abi.h"
#include "../../src/apps/lib/heap.h"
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
/* Short, repeatable hardware acceptance for writable file descriptors. */
static int fork_test(const struct cp32_app_services *s,int exec_child)
{
  volatile unsigned local=17;
  unsigned original=s->getpid();
  unsigned *memory=(unsigned *)s->sbrk(16);
  int fd,pid,status=-1;char expected[2],value,cwd[8];
  if(memory==(void *)-1)return 91;
  *memory=23;
  if(chdir("/"))return 104;umask(0022);
  fd=open("/readme");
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
    pid=waitpid(-1,&status,0);
    for(j=0;j<8 && pids[j]!=pid;j++){}
    if(j==8 || j==3 || (seen&(1U<<j)) || status!=((j+1)<<8))return 112;
    seen|=1U<<j;
  }
  if(waitpid(-1,&status,0)!=-1 || cp32_errno!=10)return 113;
  /* Leave one status behind: parent exit must discard it. */
  pid=fork();if(pid<0)return 114;if(!pid)s->exit(0);
  return write(1,"Wait children OK\n",17)==17 ? 0:115;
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
    if(depth==2) {
      if(fork()!=-1)s->exit(117);
    } else if(tree_test(s,depth+1))s->exit(118);
    s->exit(9);
  }
  if(waitpid(0,&status,WNOHANG)!=-1 || cp32_errno!=10)return 120;
  return local!=depth || waitpid(-pid,&status,0)!=pid || status!=(9<<8);
}
static int io_check(void)
{
  char data[64];int fd,n;unsigned at=0,j;
  struct cp32_app_stat st;
  fd=open("/wtest");if(fd<0)return 31;
  if(fstat(fd,&st) || st.size!=1026)return 32;
  while((n=read(fd,data,sizeof(data)))>0) {
    for(j=0;j<(unsigned)n;j++,at++) {
      char expected=at<4 ? "CP32"[at]:at<580 ? 'x':0;
      if(at>=510 && at<514)expected="ABCD"[at-510];
      if(at==1024)expected='Z';if(at==1025)expected='!';
      if(data[j]!=expected)return 33;
    }
  }
  if(n || at!=1026 || close(fd))return 34;
  return 0;
}
static int io_test(void)
{
  char data[64];int fd,copy,other,r;unsigned i;struct cp32_app_stat st;
  fd=open_flags("/wtest",O_RDWR|O_CREAT|O_EXCL,0600);
  if(fd<0)return 20;
  if(write(fd,"old",3)!=3 || (copy=dup(fd))<0)return 21;
  other=open_flags("/wtest",O_WRONLY|O_TRUNC,0);
  if(other<0 || read(other,data,1)!=-1 || cp32_errno!=EBADF || close(other))return 22;
  if(fstat(fd,&st) || st.size || lseek(fd,0,0))return 23;
  if(write(copy,"CP32",4)!=4 || lseek(fd,0,1)!=4)return 24;
  for(i=0;i<64;i++)data[i]='x';
  for(i=0;i<9;i++)if(write(fd,data,64)!=64)return 25;
  if(lseek(fd,510,0)!=510 || write(fd,"ABCD",4)!=4)return 26;
  if(lseek(fd,1024,0)!=1024 || write(copy,"Z",1)!=1)return 27;
  other=open_flags("/wtest",O_WRONLY|O_APPEND,0);
  if(other<0 || lseek(other,0,0) || write(other,"!",1)!=1 || close(other))return 28;
  if(lseek(fd,0,2)!=1026 || open_flags("/wtest",O_WRONLY|O_CREAT|O_EXCL,0600)!=-1 || cp32_errno!=EEXIST)return 29;
  if(close(fd) || close(copy))return 30;
  r=io_check();if(r)return r;
  fd=open("/wtest");
  if(fd<0 || write(fd,"bad",3)!=-1 || cp32_errno!=EBADF)return 35;
  /* Intentionally leave fd open: normal exit must reclaim it. */
  return 0;
}
#if !ROOT_RAM
/* This acceptance command creates an SD file; omit it from RAM recovery's
 * embedded demo application while retaining the kernel's process-state API. */
/* Process-local state must survive exec, while CLOEXEC applies at commit. */
/* More than 64 names using one inode: fits the small demo volume. */
static int full_rename_test(void)
{
  int a,b;char c,cwd[32];
  a=open_flags("/ra",O_CREAT|O_EXCL|O_RDWR,0600);
  b=open_flags("/rb",O_CREAT|O_EXCL|O_RDWR,0600);
  if(a<0 || b<0 || write(a,"A",1)!=1 || write(b,"B",1)!=1)return 192;
  if(rename("/ra","/rb") || pread(b,&c,1,0)!=1 || c!='B')return 193;
  if(close(a) || close(b) || unlink("/rb"))return 194;
  if(mkdir("/rt",0700) || mkdir("/rt/a",0700) || mkdir("/rt/b",0700))return 195;
  if(chdir("/rt/a") || rename("/rt/a","/rt/b"))return 196;
  if(!getcwd(cwd,sizeof(cwd)) || cwd[4]!='b')return 197;
  if(rename("/rt","/rt/b/bad")!=-1 || cp32_errno!=EINVAL)return 198;
  if(rename("/rt/b","/rt")!=-1 || cp32_errno!=ENOTEMPTY)return 199;
  if(rename("/rt","/ru") || !getcwd(cwd,sizeof(cwd)) || cwd[2]!='u')return 200;
  if(rename("/ru/b","/rv") || chdir("..") || !getcwd(cwd,sizeof(cwd)) || cwd[1])return 201;
  if(rmdir("/rv") || rmdir("/ru"))return 202;
  return 0;
}
static int growth_test(void)
{
  char name[]="/gtest/n00";struct cp32_app_fsinfo a,b;
  struct cp32_app_stat st;struct cp32_app_dirent entry;int fd,r;unsigned i,n=0;
  if(fsinfo(&a) || a.free_zones<2 || a.free_inodes<3)return 180;
  if(mkdir("/gtest",0700))return 181;
  fd=open_flags("/gtest/base",O_CREAT|O_EXCL|O_RDWR,0600);
  if(fd<0 || close(fd))return 182;
  for(i=0;i<70;i++) {
    name[8]='0'+i/10;name[9]='0'+i%10;
    if(link("/gtest/base",name))return 183;
  }
  if(stat("/gtest",&st) || st.size!=73*16)return 184;
  fd=opendir("/gtest");if(fd<0)return 185;
  while((r=readdir(fd,&entry))>0)n++;
  if(r || n!=73 || close(fd))return 186;
  if(rename_noreplace("/gtest/n69","/gtest/last") || unlink("/gtest/last"))return 187;
  fd=open_flags("/gtest/new",O_CREAT|O_EXCL|O_RDWR,0600);
  if(fd<0 || close(fd) || stat("/gtest",&st) || st.size!=73*16 || unlink("/gtest/new"))return 188;
  for(i=0;i<69;i++) {
    name[8]='0'+i/10;name[9]='0'+i%10;
    if(unlink(name))return 189;
  }
  if(unlink("/gtest/base") || rmdir("/gtest"))return 190;
  if(fsinfo(&b) || a.free_zones!=b.free_zones || a.free_inodes!=b.free_inodes)return 191;
  return 0;
}
static int space_test(void)
{
  struct cp32_app_fsinfo a,b,c;int fd;
  if(fsinfo(&a) || a.zone_size!=1024 || a.name_max!=14 || !a.free_inodes || !a.free_zones)return 170;
  fd=open_flags("/stest",O_RDWR|O_CREAT|O_EXCL,0600);
  if(fd<0 || fsinfo(&b) || b.free_inodes+1!=a.free_inodes || b.free_zones!=a.free_zones)return 171;
  if(write(fd,"hi",2)!=2 || fsinfo(&c) || c.free_zones+1!=a.free_zones)return 172;
  if(unlink("/stest") || fsinfo(&b) || b.free_zones!=c.free_zones || b.free_inodes!=c.free_inodes)return 173;
  if(close(fd) || fsinfo(&b) || b.free_zones!=a.free_zones || b.free_inodes!=a.free_inodes)return 174;
  return 0;
}
static int position_test(void)
{
  char data[80],b[64];int fd,alias,reader;unsigned i;
  fd=open_flags("/ptest",O_RDWR|O_CREAT|O_EXCL,0600);
  if(fd<0 || write(fd,"hi",2)!=2 || (alias=dup(fd))<0 || (reader=open("/ptest"))<0)return 160;
  if(fcntl(fd,F_SETFL,O_APPEND) || pwrite(alias,"yo",2,0)!=2 || lseek(fd,0,1)!=2)return 161;
  if(pread(reader,b,2,0)!=2 || b[0]!='y' || b[1]!='o' || lseek(reader,0,1))return 162;
  for(i=0;i<80;i++)data[i]='A'+i%26;
  if(pwrite(fd,data,80,7150)!=80 || lseek(alias,0,1)!=2 || !(fcntl(fd,F_GETFL,0)&O_APPEND))return 163;
  if(pread(reader,b,64,2)!=64)return 164;
  for(i=0;i<64;i++)if(b[i])return 165;
  if(pread(reader,b,18,7150)!=18)return 166;
  for(i=0;i<18;i++)if(b[i]!=data[i])return 167;
  if(pread(reader,b,62,7168)!=62)return 166;
  for(i=0;i<62;i++)if(b[i]!=data[i+18])return 167;
  if(pwrite(reader,"x",1,0)!=-1 || cp32_errno!=EBADF || pread(fd,b,1,-1)!=-1 || cp32_errno!=EINVAL)return 168;
  if(unlink("/ptest") || pread(fd,b,2,0)!=2 || b[0]!='y' || b[1]!='o' || close(fd) || close(alias) || close(reader))return 169;
  return 0;
}
static int fchmod_test(void)
{
  struct cp32_app_stat a,b;int fd,reader;char data[2];
  fd=open_flags("/htest",O_RDWR|O_CREAT|O_EXCL,0600);
  if(fd<0 || write(fd,"ok",2)!=2 || (reader=open("/htest"))<0 || fstat(fd,&a))return 150;
  umask(0777);
  if(fchmod(reader,0440) || fstat(fd,&b) || b.mode!=0100440 || b.inode!=a.inode || b.size!=2 || lseek(fd,0,1)!=2)return 151;
  if(open_flags("/htest",O_WRONLY,0)!=-1 || cp32_errno!=EACCES)return 152;
  if(unlink("/htest") || fchmod(reader,0600) || fstat(fd,&b) || b.mode!=0100600 || b.links)return 153;
  if(fchmod(reader,01000)!=-1 || cp32_errno!=EINVAL || read(reader,data,2)!=2 || data[0]!='o' || data[1]!='k')return 154;
  if(close(fd) || close(reader) || fchmod(reader,0600)!=-1 || cp32_errno!=EBADF)return 155;
  umask(0022);
  if(mkdir("/htest",0700) || (fd=opendir("/htest"))<0 || fchmod(fd,0750) || fstat(fd,&b) || b.mode!=0040750 || close(fd) || rmdir("/htest"))return 156;
  return 0;
}
static int dupfd_test(void)
{
  int fd,a,b,c;char data[2];
  fd=open_flags("/ftest",O_RDWR|O_CREAT|O_EXCL,0600);
  if(fd!=3 || write(fd,"hi",2)!=2 || fcntl(fd,F_SETFD,1))return 140;
  a=fcntl(fd,F_DUPFD,5);b=fcntl(fd,F_DUPFD,5);
  if(a!=5 || b!=6 || fcntl(a,F_GETFD,0) || fcntl(fd,F_GETFD,0)!=1)return 141;
  if(fcntl(fd,F_DUPFD,5)!=-1 || cp32_errno!=EMFILE)return 142;
  c=fcntl(fd,F_DUPFD,0);if(c!=4)return 143;
  if(fcntl(fd,F_DUPFD,7)!=-1 || cp32_errno!=EINVAL)return 144;
  if(lseek(a,0,0) || read(b,data,1)!=1 || data[0]!='h' || read(c,data,1)!=1 || data[0]!='i')return 145;
  if(fcntl(a,F_SETFL,O_APPEND) || !(fcntl(fd,F_GETFL,0)&O_APPEND))return 146;
  if(close(a) || fcntl(a,F_DUPFD,0)!=-1 || cp32_errno!=EBADF || fcntl(fd,F_DUPFD,4)!=5)return 147;
  if(unlink("/ftest") || close(fd) || close(a) || close(b) || close(c))return 148;
  return 0;
}
static int dup2_test(void)
{
  struct cp32_app_stat a,b;char data[2];int src,target,alias,reader;
  src=open_flags("/qtest",O_RDWR|O_CREAT|O_EXCL,0600);
  target=open_flags("/qold",O_RDWR|O_CREAT|O_EXCL,0600);
  if(src!=3 || target!=4 || write(src,"hi",2)!=2 || (alias=dup(src))!=5 || (reader=open("/qtest"))!=6)return 131;
  if(fcntl(src,F_SETFD,FD_CLOEXEC) || dup2(src,src)!=src || fcntl(src,F_GETFD,0)!=1)return 132;
  if(fcntl(target,F_SETFD,FD_CLOEXEC) || unlink("/qold") || dup2(src,target)!=target || fcntl(target,F_GETFD,0))return 133;
  if(fstat(src,&a) || fstat(target,&b) || a.inode!=b.inode || lseek(target,0,1)!=2)return 134;
  if(lseek(alias,0,0) || write(target,"yo",2)!=2 || read(reader,data,2)!=2 || data[0]!='y' || data[1]!='o')return 135;
  if(dup2(99,target)!=-1 || cp32_errno!=EBADF || fstat(target,&b) || b.inode!=a.inode)return 136;
  if(close(reader) || dup2(reader,target)!=-1 || cp32_errno!=EBADF || dup2(src,reader)!=reader)return 137;
  if(fcntl(target,F_SETFL,O_APPEND) || !(fcntl(src,F_GETFL,0)&O_APPEND))return 138;
  if(unlink("/qtest") || close(src) || close(target) || close(alias) || close(reader))return 139;
  return 0;
}
static int resize_test(void)
{
  struct cp32_app_stat st;char b[64];int fd,copy,reader;unsigned i;
  fd=open_flags("/ztest",O_RDWR|O_CREAT|O_EXCL,0600);
  if(fd<0 || write(fd,"hello",5)!=5 || (copy=dup(fd))<0 || (reader=open("/ztest"))<0)return 120;
  if(ftruncate(reader,0)!=-1 || cp32_errno!=EBADF)return 121;
  if(ftruncate(copy,2) || lseek(fd,0,1)!=5 || fstat(reader,&st) || st.size!=2)return 122;
  if(ftruncate(fd,8193) || lseek(copy,0,1)!=5 || lseek(reader,0,0) || read(reader,b,64)!=64 || b[0]!='h' || b[1]!='e')return 123;
  for(i=2;i<64;i++)if(b[i])return 124;
  if(lseek(reader,8192,0)!=8192 || read(reader,b,1)!=1 || b[0])return 125;
  if(lseek(fd,8192,0)!=8192 || write(fd,"X",1)!=1 || unlink("/ztest") || ftruncate(copy,0))return 126;
  if(fstat(reader,&st) || st.size || st.links || ftruncate(fd,16) || lseek(reader,0,0) || read(reader,b,16)!=16)return 127;
  for(i=0;i<16;i++)if(b[i])return 128;
  if(ftruncate(fd,-1)!=-1 || cp32_errno!=EINVAL || ftruncate(fd,263*1024+1)!=-1 || cp32_errno!=EFBIG)return 129;
  if(close(fd) || close(copy) || close(reader))return 130;
  return 0;
}
static int rename_test(void)
{
  struct cp32_app_stat a,b;char data[2];int fd;
  if(mkdir("/ntest",0700) || chdir("/ntest"))return 110;
  fd=open_flags("a",O_RDWR|O_CREAT|O_EXCL,0600);
  if(fd<0 || write(fd,"hi",2)!=2 || fstat(fd,&a))return 111;
  if(rename_noreplace("a","b") || stat("a",&b)!=-1 || cp32_errno!=ENOENT)return 112;
  if(stat("b",&b) || b.inode!=a.inode || b.links!=1 || b.size!=2)return 113;
  if(rename_noreplace("b","/readme")!=-1 || cp32_errno!=EEXIST)return 114;
  if(mkdir("sub",0700) || rename_noreplace("b","sub/c"))return 115;
  if(stat("b",&b)!=-1 || cp32_errno!=ENOENT || stat("sub/c",&b) || b.inode!=a.inode || b.links!=1)return 116;
  if(lseek(fd,0,0) || write(fd,"yo",2)!=2 || lseek(fd,0,0) || read(fd,data,2)!=2 || data[0]!='y' || data[1]!='o')return 117;
  if(link("sub/c","alias") || rename_noreplace("sub/c","alias") || stat("sub/c",&b) || b.links!=2 || rename_noreplace("alias","alias"))return 118;
  if(unlink("sub/c") || unlink("alias") || close(fd) || rmdir("sub") || chdir("/") || rmdir("ntest"))return 119;
  return 0;
}
static int rmdir_test(void)
{
  struct cp32_app_stat st;int fd;
  if(mkdir("/rtest",0700) || chdir("/rtest") || mkdir("sub",0700))return 100;
  if(rmdir("/rtest")!=-1 || cp32_errno!=EBUSY)return 101;
  if(rmdir(".")!=-1 || cp32_errno!=EINVAL)return 102;
  if(chdir("/") || rmdir("rtest")!=-1 || cp32_errno!=ENOTEMPTY)return 103;
  fd=opendir("rtest/sub");
  if(fd<0 || rmdir("rtest/sub")!=-1 || cp32_errno!=EBUSY || close(fd))return 104;
  if(rmdir("rtest/sub") || stat("rtest",&st) || st.links!=2)return 105;
  if(rmdir("rtest") || stat("rtest",&st)!=-1 || cp32_errno!=ENOENT)return 106;
  if(rmdir("/")!=-1 || cp32_errno!=EBUSY)return 107;
  if(rmdir("readme")!=-1 || cp32_errno!=ENOTDIR)return 108;
  if(mkdir("rtest",0700) || rmdir("rtest"))return 109;
  return 0;
}
static int chmod_test(void)
{
  struct cp32_app_stat before,after;char data[2];int fd;
  if(chdir("/boot"))return 90;
  fd=open_flags("../mtest",O_RDWR|O_CREAT|O_EXCL,0600);
  if(fd<0)return 91;
  if(write(fd,"ok",2)!=2 || link("../mtest","malias") || fstat(fd,&before))return 92;
  umask(0777);
  if(chmod("malias",0444) || stat("../mtest",&after) || after.mode!=0100444 || after.inode!=before.inode || after.links!=2 || after.size!=2)return 93;
  if(open_flags("../mtest",O_WRONLY,0)!=-1 || cp32_errno!=EACCES)return 94;
  if(chmod("../mtest",0) || open("malias")!=-1 || cp32_errno!=EACCES)return 95;
  if(lseek(fd,0,0) || write(fd,"yo",2)!=2 || lseek(fd,0,0) || read(fd,data,2)!=2 || data[0]!='y' || data[1]!='o')return 96;
  if(chmod("malias",0640) || fstat(fd,&after) || after.mode!=0100640)return 97;
  if(chmod("malias",01000)!=-1 || cp32_errno!=EINVAL)return 98;
  if(unlink("../mtest") || unlink("malias") || close(fd) || chdir("/"))return 99;
  return 0;
}
static int link_test(void)
{
  struct cp32_app_stat a,b;char data[2];int fd,other;
  if(chdir("/boot"))return 80;
  fd=open_flags("../ltest",O_RDWR|O_CREAT|O_EXCL,0600);
  if(fd<0)return 81;
  if(write(fd,"hi",2)!=2 || link("../ltest","lalias"))return 82;
  if(stat("../ltest",&a) || stat("lalias",&b) || a.inode!=b.inode || a.links!=2 || b.links!=2)return 83;
  if(link("../ltest","lalias")!=-1 || cp32_errno!=EEXIST)return 84;
  other=open_flags("lalias",O_RDWR,0);
  if(other<0 || write(other,"yo",2)!=2 || lseek(fd,0,0) || read(fd,data,2)!=2 || data[0]!='y' || data[1]!='o')return 85;
  if(unlink("../ltest") || fstat(other,&b) || b.links!=1)return 86;
  if(link("../ltest","missing")!=-1 || cp32_errno!=ENOENT)return 87;
  if(unlink("lalias") || fstat(fd,&a) || a.links || lseek(other,0,0) || read(other,data,2)!=2 || data[0]!='y' || data[1]!='o')return 88;
  if(close(fd) || close(other) || chdir("/"))return 89;
  return 0;
}
static int mkdir_test(void)
{
  struct cp32_app_stat parent,child,dot;int fd;
  umask(0077);
  if(mkdir("/dtest",0777))return 70;
  if(stat("/dtest",&parent) || (parent.mode&0777)!=0700 || parent.links!=2)return 71;
  if(mkdir("/dtest",0777)!=-1 || cp32_errno!=EEXIST)return 72;
  if(chdir("/dtest") || mkdir("sub",0755))return 73;
  if(stat("sub",&child) || (child.mode&0777)!=0700 || stat("sub/.",&dot) || dot.inode!=child.inode)return 74;
  if(stat("sub/..",&dot) || dot.inode!=parent.inode || dot.links!=3)return 75;
  fd=creat("sub/a",0666);
  if(fd<0 || write(fd,"ok",2)!=2 || close(fd))return 76;
  if(mkdir("sub/a/x",0777)!=-1 || cp32_errno!=ENOTDIR)return 77;
  if(unlink("sub/a") || chdir("/"))return 78;
  return 0;
}
static int unlink_test(void)
{
  struct cp32_app_stat old,now;char b[4];int fd,alias,reader,fresh;
  fd=open_flags("/utest",O_RDWR|O_CREAT|O_EXCL,0600);
  if(fd<0)return 60;
  if(write(fd,"old",3)!=3 || fstat(fd,&old) || (alias=dup(fd))<0 || (reader=open("/utest"))<0)return 61;
  if(unlink("/utest") || stat("/utest",&now)!=-1 || cp32_errno!=ENOENT)return 62;
  if(fstat(fd,&now) || now.links || now.inode!=old.inode)return 63;
  fresh=open_flags("/utest",O_RDWR|O_CREAT|O_EXCL,0600);
  if(fresh<0 || write(fresh,"new",3)!=3 || fstat(fresh,&now) || now.inode==old.inode)return 64;
  if(write(alias,"!",1)!=1 || read(reader,b,4)!=4 || b[0]!='o' || b[1]!='l' || b[2]!='d' || b[3]!='!')return 65;
  if(close(fd) || close(alias) || fstat(reader,&now) || now.size!=4 || close(reader))return 66;
  if(lseek(fresh,0,0) || read(fresh,b,3)!=3 || b[0]!='n' || b[1]!='e' || b[2]!='w')return 67;
  if(unlink("/utest") || close(fresh))return 68;
  fd=open_flags("/utest",O_RDWR|O_CREAT|O_EXCL,0600);
  if(fd<0 || fstat(fd,&now) || now.inode!=old.inode || unlink("/utest") || close(fd))return 69;
  return 0;
}
static int state_test(int child)
{
  char cwd[256],data[4];int fd,copy;
  struct cp32_app_stat st;
  if(child) {
    if(!getcwd(cwd,sizeof(cwd)) || cwd[0]!='/' || cwd[1]!='b' || cwd[2]!='o' || cwd[3]!='o' || cwd[4]!='t' || cwd[5])return 51;
    if(umask(0022)!=0077)return 52;
    if(read(4,data,1)!=-1 || cp32_errno!=EBADF)return 53;
    if(lseek(3,0,1)!=2 || lseek(3,0,0) || write(3,"!",1)!=1)return 54;
    if(fstat(3,&st) || st.size!=3 || (st.mode&0777)!=0600)return 55;
    if(lseek(3,0,0) || read(3,data,3)!=3 || data[0]!='o' || data[1]!='k' || data[2]!='!')return 56;
    return 0; /* Exit owns final descriptor cleanup. */
  }
  if(chdir("/boot") || !getcwd(cwd,sizeof(cwd)))return 40;
  if(umask(0077)!=0022)return 41;
  fd=open_flags("/statefile",O_RDWR|O_CREAT|O_EXCL,0666);
  if(fd!=3 || write(fd,"ok",2)!=2 || (copy=dup(fd))!=4)return 42;
  if(fcntl(copy,F_SETFD,FD_CLOEXEC) || fcntl(fd,F_GETFD,0))return 43;
  if(fcntl(copy,F_SETFL,O_APPEND) || fcntl(fd,F_GETFL,0)!=(O_RDWR|O_APPEND))return 44;
  {
    const char *args[]={"hello","--state-child",0};
    if(execv("/missing",args)!=-1 || cp32_errno!=ENOENT || fcntl(copy,F_GETFD,0)!=1)return 45;
    execv("hello",args); /* relative to the child's /boot, not shell cwd */
  }
  return 46;
}
#endif
int app_main(unsigned argc,char **argv,char **envp,const struct cp32_app_services *s)
{
  unsigned i,n;

  if(!s || (s->version<1 || s->version>27) || !s->write || !s->exit || started) return 1;
  started=1;
#if !ROOT_RAM
  if(option(argc,argv,"--sync")) {
    int fd;
    if(io_init(s))return 79;
    fd=open("/readme");if(fd<0)return 1;
    if(fsync(fd) || close(fd) || sync())return 2;
    if(fsync(fd)!=-1 || cp32_errno!=EBADF)return 3;
    return write(1,"Sync OK\n",8)==8 ? 0:4;
  }
  if(option(argc,argv,"--rename")) {
    int r;if(io_init(s))return 79;r=full_rename_test();
    if(!r)write(1,"Rename OK\n",10);
    return r;
  }
  if(option(argc,argv,"--grow")) {
    int r;if(io_init(s))return 79;r=growth_test();
    if(!r)write(1,"Growth OK\n",10);
    return r;
  }
  if(option(argc,argv,"--space")) {
    int r;if(io_init(s))return 79;r=space_test();
    if(!r)write(1,"Space OK\n",9);
    return r;
  }
  if(option(argc,argv,"--at")) {
    int r;if(io_init(s))return 79;r=position_test();
    if(!r)write(1,"PosIO OK\n",9);
    return r;
  }
  if(option(argc,argv,"--fmode")) {
    int r;if(io_init(s))return 79;r=fchmod_test();
    if(!r)write(1,"Fchmod OK\n",10);
    return r;
  }
  if(option(argc,argv,"--fcntl")) {
    int r;if(io_init(s))return 79;r=dupfd_test();
    if(!r)write(1,"Dupfd OK\n",9);
    return r;
  }
  if(option(argc,argv,"--dup")) {
    int r;if(io_init(s))return 79;r=dup2_test();
    if(!r)write(1,"Dup2 OK\n",8);
    return r;
  }
  if(option(argc,argv,"--size")) {
    int r;if(io_init(s))return 79;r=resize_test();
    if(!r)write(1,"Resize OK\n",10);
    return r;
  }
  if(option(argc,argv,"--move")) {
    int r;if(io_init(s))return 79;r=rename_test();
    if(!r)write(1,"Rename OK\n",10);
    return r;
  }
  if(option(argc,argv,"--rmdir")) {
    int r;if(io_init(s))return 79;r=rmdir_test();
    if(!r)write(1,"Rmdir OK\n",9);
    return r;
  }
  if(option(argc,argv,"--mode")) {
    int r;if(io_init(s))return 79;r=chmod_test();
    if(!r)write(1,"Chmod OK\n",9);
    return r;
  }
  if(option(argc,argv,"--link")) {
    int r;if(io_init(s))return 79;r=link_test();
    if(!r)write(1,"Link OK\n",8);
    return r;
  }
  if(option(argc,argv,"--dir")) {
    int r;if(io_init(s))return 79;r=mkdir_test();
    if(!r)write(1,"Mkdir OK\n",9);
    return r;
  }
  if(option(argc,argv,"--unlink")) {
    int r;if(io_init(s))return 59;r=unlink_test();
    if(!r)write(1,"Unlink OK\n",10);
    return r;
  }
  if(option(argc,argv,"--state") || option(argc,argv,"--state-child")) {
    int r;if(io_init(s))return 39;
    r=state_test(option(argc,argv,"--state-child"));
    if(!r)write(1,"FS state OK\n",12);
    return r;
  }
#endif
  if(option(argc,argv,"--file") || option(argc,argv,"--check")) {
    int r;if(io_init(s))return 19;
    r=option(argc,argv,"--file") ? io_test():io_check();
    if(!r)write(1,"File IO OK\n",11);
    else {
      /* Preserve errno before writing the diagnostic itself. */
      unsigned error=cp32_errno;
      char message[]="File IO stage=00 errno=00\n";
      message[14]='0'+r/10;message[15]='0'+r%10;
      message[24]='0'+error%10;message[23]='0'+(error/10)%10;
      write(1,message,sizeof(message)-1);
    }
    return r;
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
    if(execv("/readme",next)!=-1 || cp32_errno!=EACCES)return 1;
    if(option(argc,argv,"--exec-fail"))return write(1,"Exec failure recovery OK\n",24)==24 ? 0:1;
    if(open("/readme")!=3 || read(3,a,5)!=5)return 1;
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
  if(option(argc,argv,"--files")) {
    int fd[4],k;char a[8],b[8];
    if(io_init(s))return 1;
    for(k=0;k<4;k++)if((fd[k]=open("/readme"))!=k+3)return 1;
    if(open("/readme")!=-1 || cp32_errno!=EMFILE)return 1;
    if(read(fd[0],a,5)!=5 || read(fd[1],b,5)!=5)return 1;
    for(k=0;k<5;k++)if(a[k]!=b[k])return 1;
    if(lseek(fd[0],0,1)!=5 || lseek(fd[1],0,1)!=5 ||
       lseek(fd[0],-1,2)!=60 || read(fd[0],a,8)!=1 || a[0]!='\n' ||
       read(fd[0],a,8)!=0)return 1;
    if(close(fd[0]) || close(fd[0])!=-1 || cp32_errno!=EBADF)return 1;
    if(open("/missing")!=-1 || cp32_errno!=ENOENT)return 1;
    if(open("/boot")!=-1 || cp32_errno!=EISDIR)return 1;
    /* Deliberately leave three handles to exercise normal-exit cleanup. */
    return write(1,"File API OK\n",12)==12 ? 0 : 1;
  }
  if(option(argc,argv,"--errno")) {
    char byte;
    if(io_init(s)) return 1;
    if(read(1,&byte,1)!=-1 || cp32_errno!=EBADF ||
       write(1,0,1)!=-1 || cp32_errno!=EFAULT ||
       readline(&byte,1)!=-1 || cp32_errno!=EINVAL ||
       write(1,0,0)!=0 || cp32_errno!=EINVAL) return 1;
    return write(1,"I/O errno OK\n",13)==13 ? 0 : 1;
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
  if(option(argc,argv,"--io")) {
    char line[64];int count;
    if(io_init(s) || write(1,"Standard input: ",16)!=16) return 1;
    count=read(0,line,sizeof(line));
    if(count<0 || write(2,"Read: ",6)!=6 ||
       write(1,line,(unsigned)count)!=count) return 1;
    if(read(1,line,1)!=-1 || write(0,line,1)!=-1) return 1;
    return 0;
  }
  if(option(argc,argv,"--read")) {
    char line[64];int count;
    if(s->version<5 || !s->read) return 1;
    if(s->write("Type a line: ",13)!=13) return 1;
    count=s->read(line,sizeof(line));
    if(count<0 || count>(int)sizeof(line)) return 1;
    if(s->write("Read: ",6)!=6 || s->write(line,(unsigned)count)!=count) return 1;
    return 0;
  }
  if(option(argc,argv,"--trim")) {
    void *base,*a,*b,*top;
    if(heap_init(s)) return 1;
    base=s->sbrk(0);a=malloc(32);top=s->sbrk(0);b=malloc(64);
    if(!a || !b || heap_trim()!=0) return 1;
    free(b);
    if(heap_trim()<=0 || s->sbrk(0)!=top) return 1;
    free(a);
    if(heap_trim()<=0 || s->sbrk(0)!=base || heap_trim()!=0) return 1;
    a=malloc(32);if(!a) return 1;free(a);
    if(heap_trim()<=0 || s->sbrk(0)!=base) return 1;
    return s->write("Heap trim OK\n",13)==13 ? 0 : 1;
  }
  if(option(argc,argv,"--resize")) {
    unsigned char *a,*b,*c; void *top;
    if(heap_init(s)) return 1;
    a=malloc(32); b=malloc(96); c=malloc(32);
    if(!a || !b || !c) return 1;
    for(i=0;i<32;i++) {a[i]=(unsigned char)i;c[i]=77;}
    top=s->sbrk(0); free(b);
    if(realloc(a,112)!=a || s->sbrk(0)!=top) return 1;
    for(i=0;i<32;i++) if(a[i]!=(unsigned char)i || c[i]!=77) return 1;
    if(realloc(a,16)!=a) return 1;
    b=malloc(64);
    if(!b || s->sbrk(0)!=top) return 1;
    free(a);free(b);free(c);
    return s->write("Resize in place OK\n",sizeof("Resize in place OK\n")-1)==
      (int)(sizeof("Resize in place OK\n")-1) ? 0 : 1;
  }
  if(option(argc,argv,"--alloc")) {
    unsigned char *a,*b;
    if(heap_init(s)) return 1;
    a=calloc(4,8);
    if(!a) return 1;
    for(i=0;i<32;i++) { if(a[i]) return 1; a[i]=(unsigned char)(i+1); }
    b=realloc(a,96);
    if(!b) return 1;
    for(i=0;i<32;i++) if(b[i]!=(unsigned char)(i+1)) return 1;
    if(realloc(b,0xffffffffU) || calloc(0x80000000U,2)) return 1;
    for(i=0;i<32;i++) if(b[i]!=(unsigned char)(i+1)) return 1;
    if(realloc(b,16)!=b || realloc(b,0)) return 1;
    a=calloc(4,8);
    if(!a) return 1;
    for(i=0;i<32;i++) if(a[i]) return 1;
    free(a);
    return s->write("Calloc/realloc OK\n",sizeof("Calloc/realloc OK\n")-1)==(int)(sizeof("Calloc/realloc OK\n")-1) ? 0 : 1;
  }
  if(option(argc,argv,"--malloc")) {
    unsigned char *a,*b,*c;
    if(heap_init(s)) return 1;
    a=malloc(32); b=malloc(48);
    if(!a || !b || a==b) return 1;
    for(i=0;i<32;i++) a[i]=(unsigned char)i;
    for(i=0;i<48;i++) b[i]=(unsigned char)(i+32);
    free(a); c=malloc(16);
    if(c!=a) return 1;
    for(i=0;i<48;i++) if(b[i]!=(unsigned char)(i+32)) return 1;
    free(c); free(b);
    c=malloc(80);
    if(c!=a || malloc(0xffffffffU)) return 1;
    free(c);
    return s->write("Malloc/free OK\n",15)==15 ? 0 : 1;
  }
  if(option(argc,argv,"--heap")) {
    unsigned char *base;
    if(s->version<4 || !s->sbrk) return 1;
    base=s->sbrk(0);
    if(base==(void *)-1 || s->sbrk(32)!=base) return 1;
    for(i=0;i<32;i++) { if(base[i]) return 1; base[i]=(unsigned char)(i+1); }
    if(s->sbrk(0)!=base+32 || s->sbrk(0x7fffffff)!=(void *)-1 ||
       s->sbrk(0)!=base+32 || s->sbrk(-32)!=base+32 ||
       s->sbrk(-1)!=(void *)-1 || s->sbrk(32)!=base) return 1;
    for(i=0;i<32;i++) if(base[i]) return 1;
    if(s->sbrk(-32)!=base+32) return 1;
    return s->write("Heap grow/shrink OK\n",20)==20 ? 0 : 1;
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
