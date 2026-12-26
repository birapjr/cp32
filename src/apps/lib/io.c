/* MINIX read/write expose byte counts, including short transfers. Adapt the
 * bootstrap's bounded callbacks to standard streams and owned file handles. */
#include "io.h"
#include <stdint.h>
int cp32_errno;
static int io_error(int code) {cp32_errno=code;return -1;}
static const struct cp32_app_services *api;
int io_init(const struct cp32_app_services *services)
{
  if(api || !services || services->version<5 || !services->read || !services->write)
    return io_error(EINVAL);
  api=services;
  return 0;
}
int read(int fd,void *buffer,unsigned count)
{
  int n;
  if(!api) return io_error(EINVAL);
  if(fd!=0 && (fd<3 || fd>=3+APP_FILE_MAX || api->version<6 || !api->file)) return io_error(EBADF);
  if(count>0x7fffffffU) return io_error(EINVAL);
  if(!buffer && count) return io_error(EFAULT);
  if(!count && !fd) return 0;
  if(count>64) count=64;
  if(fd) {
    n=api->file(APP_READ,fd,buffer,count);
    return n<0 ? io_error(-n) : (unsigned)n>count ? io_error(EIO) : n;
  }
  n=api->read(buffer,count);
  if(n<0)return io_error(api->version>=37 ? -n:EIO);
  return (unsigned)n>count ? io_error(EIO) : n;
}
int write(int fd,const void *buffer,unsigned count)
{
  unsigned done=0;
  if(!api) return io_error(EINVAL);
  if(fd!=1 && fd!=2 && (fd<3 || fd>=3+APP_FILE_MAX || api->version<9 || !api->file)) return io_error(EBADF);
  if(count>0x7fffffffU) return io_error(EINVAL);
  if(!buffer && count) return io_error(EFAULT);
  if(!count && fd>=3) {
    int r=api->file(APP_WRITE,fd,(void *)buffer,0);return r<0 ? io_error(-r):r;
  }
  while(done<count) {
    unsigned chunk=count-done;
    int n;
    if(chunk>(fd>=3 ? 64U:256U))chunk=fd>=3 ? 64:256;
    n=fd>=3 ? api->file(APP_WRITE,fd,(char *)buffer+done,chunk):api->write((const char *)buffer+done,chunk);
    if(n<0 || (unsigned)n>chunk) {
      io_error(n<0 && (fd>=3 || api->version>=37) ? -n:EIO);return done ? (int)done : -1;
    }
    if(!n) break;
    done+=(unsigned)n;
  }
  return (int)done;
}

int readline(char *buffer,unsigned capacity)
{
  unsigned used=0;
  if(!buffer) return io_error(EFAULT);
  if(capacity<2 || capacity>0x7fffffffU) return io_error(EINVAL);
  buffer[0]=0;
  while(used<capacity-1) {
    char c;
    int n=read(0,&c,1);
    if(n<0) return -1;
    if(!n) break;
    buffer[used++]=c;buffer[used]=0;
    if(c=='\n') break;
  }
  return (int)used;
}

static int file_call(unsigned op,int fd,void *buffer,unsigned arg)
{
  int r;
  if(!api || api->version<6 || !api->file)return io_error(ENOSYS);
  r=api->file(op,fd,buffer,arg);
  return r<0 ? io_error(-r) : r;
}
static int identity(unsigned op)
{
  int r;
  if(!api || api->version<6 || !api->file)return io_error(ENOSYS);
  r=api->file(op,0,0,0);return r<0 ? io_error(-r):r;
}
int getuid(void){return identity(APP_GETUID);}
int geteuid(void){return identity(APP_GETEUID);}
int getgid(void){return identity(APP_GETGID);}
int getegid(void){return identity(APP_GETEGID);}
static int set_identity(unsigned op,unsigned id)
{
  int r;
  if(!api || api->version<6 || !api->file)return io_error(ENOSYS);
  r=api->file(op,(int)id,0,0);return r<0 ? io_error(-r):r;
}
int setuid(unsigned uid){return set_identity(APP_SETUID,uid);}
int setgid(unsigned gid){return set_identity(APP_SETGID,gid);}
static int open_path(const char *path,unsigned op)
{
  unsigned n=0;
  if(!path)return io_error(EFAULT);
  while(n<256 && path[n])n++;
  if(n==256)return io_error(ENAMETOOLONG);
  return file_call(op,0,(void *)path,n+1);
}
int close(int fd)
{
  if(fd<3)return io_error(EBADF);
  return file_call(APP_CLOSE,fd,0,0);
}
int lseek(int fd,int offset,int whence)
{
  if(fd>=0 && fd<3)return io_error(ESPIPE);
  if(fd<0)return io_error(EBADF);
  if(whence<0 || whence>2)return io_error(EINVAL);
  return file_call(APP_SEEK_SET+whence,fd,0,(unsigned)offset);
}

int open(const char *path) {return open_path(path,APP_OPEN);}
static int directory_api(void)
{
  return api && api->version>=7 && api->file ? 0 : io_error(ENOSYS);
}
int opendir(const char *path)
{
  return directory_api() ? -1 : open_path(path,APP_OPENDIR);
}
int readdir(int fd,struct cp32_app_dirent *entry)
{
  if(!entry)return io_error(EFAULT);
  if(directory_api())return -1;
  return file_call(APP_READDIR,fd,entry,sizeof(*entry));
}
int fstat(int fd,struct cp32_app_stat *info)
{
  if(!info)return io_error(EFAULT);
  if(directory_api())return -1;
  return file_call(APP_FSTAT,fd,info,sizeof(*info));
}
int stat(const char *path,struct cp32_app_stat *info)
{
  struct cp32_app_stat_request request;
  unsigned i=0;
  if(!path || !info)return io_error(EFAULT);
  if(directory_api())return -1;
  while(i<255 && path[i]) {request.path[i]=path[i];i++;}
  if(path[i])return io_error(ENAMETOOLONG);
  request.path[i]=0;request.path[255]=0;
  if(file_call(APP_STAT,0,&request,sizeof(request)))return -1;
  *info=request.info;return 0;
}

int execv(const char *path,const char *const argv[])
{
  struct cp32_app_exec_request request;
  unsigned n=0,used=0,i;
  if(!api || api->version<8 || !api->file)return io_error(ENOSYS);
  if(!path || !argv)return io_error(EFAULT);
  while(n<255 && path[n]) {request.path[n]=path[n];n++;}
  if(path[n])return io_error(ENAMETOOLONG);
  request.path[n]=0;request.path[255]=0;
  for(i=0;i<9 && argv[i];i++) {
    n=0;
    do {
      if(used==sizeof(request.args))return io_error(E2BIG);
      request.args[used++]=argv[i][n];
    }while(argv[i][n++]);
  }
  if(!i || argv[i])return io_error(E2BIG);
  request.argc=i;
  return file_call(APP_EXEC,0,&request,sizeof(request));
}

int open_flags(const char *path,unsigned flags,unsigned mode)
{
  struct cp32_app_open_request request;unsigned n=0;
  if(!api || api->version<9)return io_error(ENOSYS);
  if(!path)return io_error(EFAULT);
  while(n<255 && path[n]){request.path[n]=path[n];n++;}
  if(path[n])return io_error(ENAMETOOLONG);
  request.path[n]=0;request.path[255]=0;request.flags=flags;request.mode=mode;
  return file_call(APP_OPEN_MODE,0,&request,sizeof(request));
}
int creat(const char *path,unsigned mode)
{return open_flags(path,O_WRONLY|O_CREAT|O_TRUNC,mode);}
int dup(int fd)
{
  if(!api || api->version<9)return io_error(ENOSYS);
  return file_call(APP_DUP,fd,0,0);
}
int pipe(int fds[2])
{
  struct cp32_app_pipe_request request;
  int r;
  if(!fds)return io_error(EFAULT);
  if(!api || api->version<38 || !api->file)return io_error(ENOSYS);
  r=file_call(APP_PIPE,0,&request,sizeof(request));
  if(r<0)return -1;
  fds[0]=request.fds[0];fds[1]=request.fds[1];return 0;
}

int chdir(const char *path)
{
  if(!api || api->version<10)return io_error(ENOSYS);
  return open_path(path,APP_CHDIR);
}
char *getcwd(char *buffer,unsigned size)
{
  if(!api || api->version<10){io_error(ENOSYS);return 0;}
  if(!buffer){io_error(EFAULT);return 0;}
  if(!size){io_error(EINVAL);return 0;}
  if(size>256)size=256;
  return file_call(APP_GETCWD,0,buffer,size)<0 ? 0:buffer;
}
int umask(unsigned mask)
{
  if(!api || api->version<10)return io_error(ENOSYS);
  return file_call(APP_UMASK,0,0,mask);
}
int fcntl(int fd,int command,unsigned argument)
{
  if(!api || api->version<10)return io_error(ENOSYS);
  if(command==F_DUPFD) {
    if(api->version<19)return io_error(ENOSYS);
    return file_call(APP_DUPFD,fd,0,argument);
  }
  if(command<F_GETFD || command>F_SETFL)return io_error(EINVAL);
  return file_call(APP_GETFD+command-F_GETFD,fd,0,argument);
}

int unlink(const char *path)
{
  if(!api || api->version<11)return io_error(ENOSYS);
  return open_path(path,APP_UNLINK);
}

int mkdir(const char *path,unsigned mode)
{
  struct cp32_app_open_request q;unsigned n=0;
  if(!api || api->version<12)return io_error(ENOSYS);
  if(!path)return io_error(EFAULT);
  while(n<255 && path[n]){q.path[n]=path[n];n++;}
  if(path[n])return io_error(ENAMETOOLONG);
  q.path[n]=0;q.path[255]=0;q.flags=0;q.mode=mode;
  return file_call(APP_MKDIR,0,&q,sizeof(q));
}

int link(const char *source,const char *destination)
{
  struct cp32_app_link_request q;unsigned i;
  if(!api || api->version<13)return io_error(ENOSYS);
  if(!source || !destination)return io_error(EFAULT);
  for(i=0;i<255 && source[i];i++)q.source[i]=source[i];
  if(source[i])return io_error(ENAMETOOLONG);
  q.source[i]=q.source[255]=0;
  for(i=0;i<255 && destination[i];i++)q.destination[i]=destination[i];
  if(destination[i])return io_error(ENAMETOOLONG);
  q.destination[i]=q.destination[255]=0;
  return file_call(APP_LINK,0,&q,sizeof(q));
}

int chmod(const char *path,unsigned mode)
{
  struct cp32_app_open_request q;unsigned n=0;
  if(!api || api->version<14)return io_error(ENOSYS);
  if(!path)return io_error(EFAULT);
  if(mode&~0777U)return io_error(EINVAL);
  while(n<255 && path[n]){q.path[n]=path[n];n++;}
  if(path[n])return io_error(ENAMETOOLONG);
  q.path[n]=q.path[255]=0;q.flags=0;q.mode=mode;
  return file_call(APP_CHMOD,0,&q,sizeof(q));
}

int rmdir(const char *path)
{
  if(!api || api->version<15)return io_error(ENOSYS);
  return open_path(path,APP_RMDIR);
}

int rename_noreplace(const char *source,const char *destination)
{
  struct cp32_app_link_request q;unsigned i;
  if(!api || api->version<16)return io_error(ENOSYS);
  if(!source || !destination)return io_error(EFAULT);
  for(i=0;i<255 && source[i];i++)q.source[i]=source[i];
  if(source[i])return io_error(ENAMETOOLONG);
  q.source[i]=q.source[255]=0;
  for(i=0;i<255 && destination[i];i++)q.destination[i]=destination[i];
  if(destination[i])return io_error(ENAMETOOLONG);
  q.destination[i]=q.destination[255]=0;
  return file_call(APP_RENAME_NOREPLACE,0,&q,sizeof(q));
}

int rename(const char *source,const char *destination)
{
  struct cp32_app_link_request q;unsigned i;
  if(!api || api->version<23)return io_error(ENOSYS);
  if(!source || !destination)return io_error(EFAULT);
  for(i=0;i<255 && source[i];i++)q.source[i]=source[i];
  if(source[i])return io_error(ENAMETOOLONG);
  q.source[i]=q.source[255]=0;
  for(i=0;i<255 && destination[i];i++)q.destination[i]=destination[i];
  if(destination[i])return io_error(ENAMETOOLONG);
  q.destination[i]=q.destination[255]=0;
  return file_call(APP_RENAME,0,&q,sizeof(q));
}

int ftruncate(int fd,int length)
{
  if(!api || api->version<17)return io_error(ENOSYS);
  if(length<0)return io_error(EINVAL);
  return file_call(APP_FTRUNCATE,fd,0,(unsigned)length);
}

int dup2(int source,int target)
{
  if(!api || api->version<18)return io_error(ENOSYS);
  if(source<3 || source>=3+APP_FILE_MAX || target<3 || target>=3+APP_FILE_MAX)
    return io_error(EBADF);
  return file_call(APP_DUP2,source,0,(unsigned)target);
}

int fchmod(int fd,unsigned mode)
{
  if(!api || api->version<20)return io_error(ENOSYS);
  if(mode&~0777U)return io_error(EINVAL);
  return file_call(APP_FCHMOD,fd,0,mode);
}

static int position_io(int fd,void *buffer,unsigned count,int offset,int writing)
{
  struct cp32_app_position_request q;unsigned done=0,i;int r;
  if(!api || api->version<21)return io_error(ENOSYS);
  if(!buffer && count)return io_error(EFAULT);
  if(offset<0 || count>0x7fffffffU-(unsigned)offset)return io_error(EINVAL);
  if(!writing && count>64)count=64;
  do {
    q.offset=(unsigned)offset+done;q.count=count-done;if(q.count>64)q.count=64;
    if(writing)for(i=0;i<q.count;i++)q.data[i]=((const char *)buffer)[done+i];
    r=file_call(writing ? APP_PWRITE:APP_PREAD,fd,&q,sizeof(q));
    if(r<0)return done ? (int)done:-1;
    if((unsigned)r>q.count){io_error(EIO);return done ? (int)done:-1;}
    if(!writing)for(i=0;i<(unsigned)r;i++)((char *)buffer)[done+i]=q.data[i];
    done+=r;if(!r || !writing)break;
  }while(done<count);
  return done;
}
int pread(int fd,void *buffer,unsigned count,int offset)
{return position_io(fd,buffer,count,offset,0);}
int pwrite(int fd,const void *buffer,unsigned count,int offset)
{return position_io(fd,(void *)buffer,count,offset,1);}

int fsinfo(struct cp32_app_fsinfo *info)
{
  if(!api || api->version<22)return io_error(ENOSYS);
  if(!info)return io_error(EFAULT);
  return file_call(APP_FSINFO,0,info,sizeof(*info));
}

int sync(void)
{
  if(!api || api->version<24)return io_error(ENOSYS);
  return file_call(APP_SYNC,0,0,0);
}
int fsync(int fd)
{
  if(!api || api->version<24)return io_error(ENOSYS);
  return file_call(APP_FSYNC,fd,0,0);
}

int time(unsigned *seconds)
{
  unsigned value;int r;
  if(!api || api->version<25)return io_error(ENOSYS);
  if(!seconds)return io_error(EFAULT);
  r=file_call(APP_TIME,0,&value,sizeof(value));if(!r)*seconds=value;return r;
}
int stime(unsigned seconds)
{
  if(!api || api->version<25)return io_error(ENOSYS);
  if(seconds>0x7fffffffU)return io_error(EINVAL);
  return file_call(APP_STIME,0,&seconds,sizeof(seconds));
}
int utime(const char *path,const struct cp32_utimbuf *times)
{
  struct cp32_app_utime_request q;unsigned i;
  if(!api || api->version<25)return io_error(ENOSYS);
  if(!path)return io_error(EFAULT);
  for(i=0;i<256 && path[i];i++)q.path[i]=path[i];
  if(i==256)return io_error(ENAMETOOLONG);
  q.path[i]=0;q.path[255]=0;q.current=times==0;
  q.atime=times ? times->actime:0;q.mtime=times ? times->modtime:0;
  if(q.atime>0x7fffffffU || q.mtime>0x7fffffffU)return io_error(EINVAL);
  return file_call(APP_UTIME,0,&q,sizeof(q));
}

int fork(void)
{
  int r;
  if(!api || api->version<26 || !api->file)return io_error(ENOSYS);
  r=api->file(APP_FORK,0,0,0);
  return r<0 ? io_error(-r):r;
}
int waitpid(int pid,int *status,unsigned options)
{
  int r;
  if(!api || api->version<26 || !api->file)return io_error(ENOSYS);
  r=api->file(APP_WAITPID,pid,status,options);
  return r<0 ? io_error(-r):r;
}

/* MINIX WAIT selects any child and blocks until a status is available. */
int wait(int *status)
{
  return waitpid(-1, status, 0);
}

static int group_call(unsigned op)
{
  int r;if(!api || api->version<27 || !api->file)return io_error(ENOSYS);
  r=api->file(op,0,0,0);return r<0 ? io_error(-r):r;
}
int getpgrp(void){return group_call(APP_GETPGRP);}
int setsid(void){return group_call(APP_SETSID);}

int times(struct cp32_app_times *times)
{
  if(!api || api->version<28 || !api->file)return io_error(ENOSYS);
  if(!times)return io_error(EFAULT);
  return file_call(APP_TIMES,0,times,sizeof(*times));
}

int yield(void)
{
  if(!api || api->version<29 || !api->file)return io_error(ENOSYS);
  return file_call(APP_YIELD,0,0,0);
}

int kill(int pid,int signal)
{
  if(!api || api->version<30 || !api->file)return io_error(ENOSYS);
  return file_call(APP_KILL,pid,0,(unsigned)signal);
}

int sigemptyset(cp32_sigset_t *set)
{
  if (!set) return io_error(EFAULT);
  *set = 0;
  return 0;
}

int sigfillset(cp32_sigset_t *set)
{
  if (!set) return io_error(EFAULT);
  *set = SIGNAL_MASK;
  return 0;
}

/* Check the number before shifting, including for a negative caller argument. */
static int signal_bit(const cp32_sigset_t *set, int signo)
{
  if (!set) return io_error(EFAULT);
  if (signo < SIGHUP || signo > SIGTERM) return io_error(EINVAL);
  return (int)SIGSET(signo);
}

int sigaddset(cp32_sigset_t *set, int signo)
{
  int bit = signal_bit(set, signo);
  if (bit < 0) return -1;
  *set |= (unsigned)bit;
  return 0;
}

int sigdelset(cp32_sigset_t *set, int signo)
{
  int bit = signal_bit(set, signo);
  if (bit < 0) return -1;
  *set &= ~(unsigned)bit;
  return 0;
}

int sigismember(const cp32_sigset_t *set, int signo)
{
  int bit = signal_bit(set, signo);
  if (bit < 0) return -1;
  return (*set & (unsigned)bit) != 0;
}

int sigprocmask(int how,const unsigned *set,unsigned *old)
{
  int r;
  if(!api || api->version<31 || !api->file)return io_error(ENOSYS);
  r=file_call(APP_SIGMASK,set ? how:4,0,set ? *set:0);
  if(r<0)return r;
  if(old)*old=(unsigned)r;
  return 0;
}
int sigpending(unsigned *set)
{
  int r;
  if(!api || api->version<31 || !api->file)return io_error(ENOSYS);
  if(!set)return io_error(EFAULT);
  r=file_call(APP_SIGPENDING,0,0,0);
  if(r<0)return r;
  *set=(unsigned)r;return 0;
}

int signal(int signal,unsigned disposition)
{
  if(!api || api->version<32 || !api->file)return io_error(ENOSYS);
  return file_call(APP_SIGNAL,signal,0,disposition);
}

int signal_handler(int signal,cp32_sighandler_t handler)
{
  if(!api || api->version<37 || !api->file)return io_error(ENOSYS);
  return file_call(APP_SIGNAL,signal,0,(unsigned)(uintptr_t)handler);
}
