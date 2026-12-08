/* MINIX read/write expose byte counts, including short transfers. Adapt the
 * bootstrap's bounded callbacks to standard streams and owned file handles. */
#include "io.h"
#include <stdint.h>
int cp32_errno;
static int io_error(int code) {cp32_errno=code;return -1;}
static const struct cp32_app_services *api;
int cp32_io_init(const struct cp32_app_services *services)
{
  if(api || !services || services->version<5 || !services->read || !services->write)
    return io_error(CP32_EINVAL);
  api=services;
  return 0;
}
/* Only this fixed probe recognizes the historical unknown-op EINVAL.
 * A descriptor operation's own EINVAL is always returned to its caller. */
static int stdfd_support(void)
{
  static int cached=-1;
  if(!api || api->version<37 || !api->file)return 0;
  if(cached<0) {
    int r=api->file(CP32_APP_FD_CAPS,0,0,0);
    if(r==-CP32_EINVAL || r==-CP32_ENOSYS)r=0;
    if(r<0)return io_error(-r);
    cached=!!(r&CP32_CAP_STDFD);
  }
  return cached;
}
int cp32_read(int fd,void *buffer,unsigned count)
{
  int n,descriptor;
  if(!api)return io_error(CP32_EINVAL);
  if((unsigned)fd>=3+CP32_APP_FILE_MAX)return io_error(CP32_EBADF);
  descriptor=fd>=3 ? api->version>=6 && api->file:stdfd_support();
  if(descriptor<0)return -1;
  if(!descriptor && fd!=0)return io_error(CP32_EBADF);
  if(count>0x7fffffffU)return io_error(CP32_EINVAL);
  if(!buffer && count)return io_error(CP32_EFAULT);
  if(!descriptor && !count)return 0;
  if(count>64)count=64;
  n=descriptor ? api->file(CP32_APP_READ,fd,buffer,count):api->read(buffer,count);
  if(n<0)return io_error(descriptor || api->version>=37 ? -n:CP32_EIO);
  return (unsigned)n>count ? io_error(CP32_EIO):n;
}
int cp32_write(int fd,const void *buffer,unsigned count)
{
  unsigned done=0;
  int descriptor;
  if(!api)return io_error(CP32_EINVAL);
  if((unsigned)fd>=3+CP32_APP_FILE_MAX)return io_error(CP32_EBADF);
  descriptor=fd>=3 ? api->version>=9 && api->file:stdfd_support();
  if(descriptor<0)return -1;
  if(!descriptor && fd!=1 && fd!=2)return io_error(CP32_EBADF);
  if(count>0x7fffffffU)return io_error(CP32_EINVAL);
  if(!buffer && count)return io_error(CP32_EFAULT);
  if(!descriptor && !count)return 0;
  do {
    unsigned chunk=count-done,limit=descriptor ? 64U:256U;
    const char *part=done ? (const char *)buffer+done:buffer;
    int n;
    if(chunk>limit)chunk=limit;
    n=descriptor ? api->file(CP32_APP_WRITE,fd,(void *)part,chunk):api->write(part,chunk);
    if(n<0 || (unsigned)n>chunk) {
      io_error(n<0 && (descriptor || api->version>=37) ? -n:CP32_EIO);
      return done ? (int)done:-1;
    }
    if(!n)break;
    done+=(unsigned)n;
  }while(done<count);
  return (int)done;
}

int cp32_readline(char *buffer,unsigned capacity)
{
  unsigned used=0;
  if(!buffer) return io_error(CP32_EFAULT);
  if(capacity<2 || capacity>0x7fffffffU) return io_error(CP32_EINVAL);
  buffer[0]=0;
  while(used<capacity-1) {
    char c;
    int n=cp32_read(0,&c,1);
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
  if(!api || api->version<6 || !api->file)return io_error(CP32_ENOSYS);
  r=api->file(op,fd,buffer,arg);
  return r<0 ? io_error(-r) : r;
}
int cp32_reboot(int mode)
{
  if(!api || api->version<37)return io_error(CP32_ENOSYS);
  return file_call(CP32_APP_REBOOT,mode,0,0);
}
int cp32_ioctl(int fd,unsigned request,void *record)
{
  if(!api || api->version<37)return io_error(CP32_ENOSYS);
  return file_call(CP32_APP_IOCTL,fd,record,request);
}
static int open_path(const char *path,unsigned op)
{
  unsigned n=0;
  if(!path)return io_error(CP32_EFAULT);
  while(n<256 && path[n])n++;
  if(n==256)return io_error(CP32_ENAMETOOLONG);
  return file_call(op,0,(void *)path,n+1);
}
int cp32_close(int fd)
{
  if(fd<0)return io_error(CP32_EBADF);
  if(fd<3){int r=stdfd_support();if(r<=0)return r<0 ? -1:io_error(CP32_EBADF);}
  return file_call(CP32_APP_CLOSE,fd,0,0);
}
int cp32_lseek(int fd,int offset,int whence)
{
  if(fd>=0 && fd<3){int r=stdfd_support();if(r<=0)return r<0 ? -1:io_error(CP32_ESPIPE);}
  if(fd<0)return io_error(CP32_EBADF);
  if(whence<0 || whence>2)return io_error(CP32_EINVAL);
  return file_call(CP32_APP_SEEK_SET+whence,fd,0,(unsigned)offset);
}

int cp32_access(const char *path,int mode)
{
  if(!api || api->version<37)return io_error(CP32_ENOSYS);
  if((unsigned)mode>7)return io_error(CP32_EINVAL);
  if(!path)return io_error(CP32_EFAULT);
  return file_call(CP32_APP_ACCESS,mode,(void *)path,0);
}
int cp32_open(const char *path) {return open_path(path,CP32_APP_OPEN);}
static int directory_api(void)
{
  return api && api->version>=7 && api->file ? 0 : io_error(CP32_ENOSYS);
}
int cp32_opendir(const char *path)
{
  return directory_api() ? -1 : open_path(path,CP32_APP_OPENDIR);
}
int cp32_readdir(int fd,struct cp32_app_dirent *entry)
{
  if(!entry)return io_error(CP32_EFAULT);
  if(directory_api())return -1;
  return file_call(CP32_APP_READDIR,fd,entry,sizeof(*entry));
}
int cp32_fstat(int fd,struct cp32_app_stat *info)
{
  if(!info)return io_error(CP32_EFAULT);
  if(directory_api())return -1;
  return file_call(CP32_APP_FSTAT,fd,info,sizeof(*info));
}
int cp32_stat(const char *path,struct cp32_app_stat *info)
{
  struct cp32_app_stat_request request;
  unsigned i=0;
  if(!path || !info)return io_error(CP32_EFAULT);
  if(directory_api())return -1;
  while(i<255 && path[i]) {request.path[i]=path[i];i++;}
  if(path[i])return io_error(CP32_ENAMETOOLONG);
  request.path[i]=0;request.path[255]=0;
  if(file_call(CP32_APP_STAT,0,&request,sizeof(request)))return -1;
  *info=request.info;return 0;
}

static int pack_exec_vector(const char *const vector[],unsigned maximum,
    char *bytes,unsigned capacity,unsigned *count)
{
  unsigned i,used=0;
  for(i=0;vector && vector[i];i++) {
    const char *entry=vector[i];
    char c;
    if(i==maximum)return io_error(CP32_E2BIG);
    do {
      if(used==capacity)return io_error(CP32_E2BIG);
      c=*entry++;
      bytes[used++]=c;
    } while(c);
  }
  *count=i;
  return 0;
}

static int pack_exec_program(struct cp32_app_exec_request *request,
    const char *path,const char *const argv[])
{
  unsigned n=0;
  if(!path || !argv)return io_error(CP32_EFAULT);
  while(n<255 && path[n]){request->path[n]=path[n];n++;}
  if(path[n])return io_error(CP32_ENAMETOOLONG);
  request->path[n]=0;request->path[255]=0;
  if(!argv[0])return io_error(CP32_E2BIG);
  return pack_exec_vector(argv,9,request->args,sizeof(request->args),&request->argc);
}

int cp32_execv(const char *path,const char *const argv[])
{
  struct cp32_app_exec_request request;
  if(!api || api->version<8 || !api->file)return io_error(CP32_ENOSYS);
  if(pack_exec_program(&request,path,argv))return -1;
  return file_call(CP32_APP_EXEC,0,&request,sizeof(request));
}

int cp32_execve(const char *path,const char *const argv[],const char *const envp[])
{
  struct cp32_app_execve_request request;
  if(!api || api->version<37 || !api->file)return io_error(CP32_ENOSYS);
  if(pack_exec_program(&request.program,path,argv) ||
     pack_exec_vector(envp,CP32_APP_EXEC_ENVC_MAX,request.env,sizeof(request.env),&request.envc))return -1;
  return file_call(CP32_APP_EXECVE,0,&request,sizeof(request));
}

int cp32_open_flags(const char *path,unsigned flags,unsigned mode)
{
  struct cp32_app_open_request request;unsigned n=0;
  if(!api || api->version<9)return io_error(CP32_ENOSYS);
  if(!path)return io_error(CP32_EFAULT);
  while(n<255 && path[n]){request.path[n]=path[n];n++;}
  if(path[n])return io_error(CP32_ENAMETOOLONG);
  request.path[n]=0;request.path[255]=0;request.flags=flags;request.mode=mode;
  return file_call(CP32_APP_OPEN_MODE,0,&request,sizeof(request));
}
int cp32_creat(const char *path,unsigned mode)
{return cp32_open_flags(path,CP32_O_WRONLY|CP32_O_CREAT|CP32_O_TRUNC,mode);}
int cp32_dup(int fd)
{
  if(!api || api->version<9)return io_error(CP32_ENOSYS);
  return file_call(CP32_APP_DUP,fd,0,0);
}

int cp32_chroot(const char *path)
{
  if(!api || api->version<37)return io_error(CP32_ENOSYS);
  if(!path)return io_error(CP32_EFAULT);
  return file_call(CP32_APP_CHROOT,0,(void *)path,0);
}

int cp32_chdir(const char *path)
{
  if(!api || api->version<10)return io_error(CP32_ENOSYS);
  return open_path(path,CP32_APP_CHDIR);
}
char *cp32_getcwd(char *buffer,unsigned size)
{
  if(!api || api->version<10){io_error(CP32_ENOSYS);return 0;}
  if(!buffer){io_error(CP32_EFAULT);return 0;}
  if(!size){io_error(CP32_EINVAL);return 0;}
  if(size>256)size=256;
  return file_call(CP32_APP_GETCWD,0,buffer,size)<0 ? 0:buffer;
}
int cp32_umask(unsigned mask)
{
  if(!api || api->version<10)return io_error(CP32_ENOSYS);
  return file_call(CP32_APP_UMASK,0,0,mask);
}
int cp32_fcntl(int fd,int command,unsigned argument)
{
  if(!api || api->version<10)return io_error(CP32_ENOSYS);
  if(command==CP32_F_DUPFD) {
    if(api->version<19)return io_error(CP32_ENOSYS);
    return file_call(CP32_APP_DUPFD,fd,0,argument);
  }
  if(command<CP32_F_GETFD || command>CP32_F_SETFL)return io_error(CP32_EINVAL);
  return file_call(CP32_APP_GETFD+command-CP32_F_GETFD,fd,0,argument);
}

int cp32_unlink(const char *path)
{
  if(!api || api->version<11)return io_error(CP32_ENOSYS);
  return open_path(path,CP32_APP_UNLINK);
}

int cp32_mkdir(const char *path,unsigned mode)
{
  struct cp32_app_open_request q;unsigned n=0;
  if(!api || api->version<12)return io_error(CP32_ENOSYS);
  if(!path)return io_error(CP32_EFAULT);
  while(n<255 && path[n]){q.path[n]=path[n];n++;}
  if(path[n])return io_error(CP32_ENAMETOOLONG);
  q.path[n]=0;q.path[255]=0;q.flags=0;q.mode=mode;
  return file_call(CP32_APP_MKDIR,0,&q,sizeof(q));
}

int cp32_link(const char *source,const char *destination)
{
  struct cp32_app_link_request q;unsigned i;
  if(!api || api->version<13)return io_error(CP32_ENOSYS);
  if(!source || !destination)return io_error(CP32_EFAULT);
  for(i=0;i<255 && source[i];i++)q.source[i]=source[i];
  if(source[i])return io_error(CP32_ENAMETOOLONG);
  q.source[i]=q.source[255]=0;
  for(i=0;i<255 && destination[i];i++)q.destination[i]=destination[i];
  if(destination[i])return io_error(CP32_ENAMETOOLONG);
  q.destination[i]=q.destination[255]=0;
  return file_call(CP32_APP_LINK,0,&q,sizeof(q));
}

int cp32_chown(const char *path,unsigned owner,unsigned group)
{
  if(!api || api->version<37)return io_error(CP32_ENOSYS);
  if(!path)return io_error(CP32_EFAULT);
  if(owner>65535 || group>65535)return io_error(CP32_EINVAL);
  return file_call(CP32_APP_CHOWN,(int)owner,(void *)path,group);
}

int cp32_chmod(const char *path,unsigned mode)
{
  struct cp32_app_open_request q;unsigned n=0;
  if(!api || api->version<14)return io_error(CP32_ENOSYS);
  if(!path)return io_error(CP32_EFAULT);
  if(mode&~CP32_APP_ALL_MODES)return io_error(CP32_EINVAL);
  while(n<255 && path[n]){q.path[n]=path[n];n++;}
  if(path[n])return io_error(CP32_ENAMETOOLONG);
  q.path[n]=q.path[255]=0;q.flags=0;q.mode=mode;
  return file_call(CP32_APP_CHMOD,0,&q,sizeof(q));
}

int cp32_rmdir(const char *path)
{
  if(!api || api->version<15)return io_error(CP32_ENOSYS);
  return open_path(path,CP32_APP_RMDIR);
}

int cp32_rename_noreplace(const char *source,const char *destination)
{
  struct cp32_app_link_request q;unsigned i;
  if(!api || api->version<16)return io_error(CP32_ENOSYS);
  if(!source || !destination)return io_error(CP32_EFAULT);
  for(i=0;i<255 && source[i];i++)q.source[i]=source[i];
  if(source[i])return io_error(CP32_ENAMETOOLONG);
  q.source[i]=q.source[255]=0;
  for(i=0;i<255 && destination[i];i++)q.destination[i]=destination[i];
  if(destination[i])return io_error(CP32_ENAMETOOLONG);
  q.destination[i]=q.destination[255]=0;
  return file_call(CP32_APP_RENAME_NOREPLACE,0,&q,sizeof(q));
}

int cp32_rename(const char *source,const char *destination)
{
  struct cp32_app_link_request q;unsigned i;
  if(!api || api->version<23)return io_error(CP32_ENOSYS);
  if(!source || !destination)return io_error(CP32_EFAULT);
  for(i=0;i<255 && source[i];i++)q.source[i]=source[i];
  if(source[i])return io_error(CP32_ENAMETOOLONG);
  q.source[i]=q.source[255]=0;
  for(i=0;i<255 && destination[i];i++)q.destination[i]=destination[i];
  if(destination[i])return io_error(CP32_ENAMETOOLONG);
  q.destination[i]=q.destination[255]=0;
  return file_call(CP32_APP_RENAME,0,&q,sizeof(q));
}

int cp32_ftruncate(int fd,int length)
{
  if(!api || api->version<17)return io_error(CP32_ENOSYS);
  if(length<0)return io_error(CP32_EINVAL);
  return file_call(CP32_APP_FTRUNCATE,fd,0,(unsigned)length);
}

int cp32_dup2(int source,int target)
{
  if(!api || api->version<18)return io_error(CP32_ENOSYS);
  if((unsigned)source>=3+CP32_APP_FILE_MAX || (unsigned)target>=3+CP32_APP_FILE_MAX)
    return io_error(CP32_EBADF);
  if(source<3 || target<3){int r=stdfd_support();if(r<=0)return r<0 ? -1:io_error(CP32_EBADF);}
  return file_call(CP32_APP_DUP2,source,0,(unsigned)target);
}

int cp32_fchmod(int fd,unsigned mode)
{
  if(!api || api->version<20)return io_error(CP32_ENOSYS);
  if(mode&~CP32_APP_ALL_MODES)return io_error(CP32_EINVAL);
  return file_call(CP32_APP_FCHMOD,fd,0,mode);
}

static int position_io(int fd,void *buffer,unsigned count,int offset,int writing)
{
  struct cp32_app_position_request q;unsigned done=0,i;int r;
  if(!api || api->version<21)return io_error(CP32_ENOSYS);
  if(!buffer && count)return io_error(CP32_EFAULT);
  if(offset<0 || count>0x7fffffffU-(unsigned)offset)return io_error(CP32_EINVAL);
  if(!writing && count>64)count=64;
  do {
    q.offset=(unsigned)offset+done;q.count=count-done;if(q.count>64)q.count=64;
    if(writing)for(i=0;i<q.count;i++)q.data[i]=((const char *)buffer)[done+i];
    r=file_call(writing ? CP32_APP_PWRITE:CP32_APP_PREAD,fd,&q,sizeof(q));
    if(r<0)return done ? (int)done:-1;
    if((unsigned)r>q.count){io_error(CP32_EIO);return done ? (int)done:-1;}
    if(!writing)for(i=0;i<(unsigned)r;i++)((char *)buffer)[done+i]=q.data[i];
    done+=r;if(!r || !writing)break;
  }while(done<count);
  return done;
}
int cp32_pread(int fd,void *buffer,unsigned count,int offset)
{return position_io(fd,buffer,count,offset,0);}
int cp32_pwrite(int fd,const void *buffer,unsigned count,int offset)
{return position_io(fd,(void *)buffer,count,offset,1);}

int cp32_fsinfo(struct cp32_app_fsinfo *info)
{
  if(!api || api->version<22)return io_error(CP32_ENOSYS);
  if(!info)return io_error(CP32_EFAULT);
  return file_call(CP32_APP_FSINFO,0,info,sizeof(*info));
}

int cp32_sync(void)
{
  if(!api || api->version<24)return io_error(CP32_ENOSYS);
  return file_call(CP32_APP_SYNC,0,0,0);
}
int cp32_fsync(int fd)
{
  if(!api || api->version<24)return io_error(CP32_ENOSYS);
  return file_call(CP32_APP_FSYNC,fd,0,0);
}

int cp32_time(unsigned *seconds)
{
  unsigned value;int r;
  if(!api || api->version<25)return io_error(CP32_ENOSYS);
  if(!seconds)return io_error(CP32_EFAULT);
  r=file_call(CP32_APP_TIME,0,&value,sizeof(value));if(!r)*seconds=value;return r;
}
int cp32_stime(unsigned seconds)
{
  if(!api || api->version<25)return io_error(CP32_ENOSYS);
  if(seconds>0x7fffffffU)return io_error(CP32_EINVAL);
  return file_call(CP32_APP_STIME,0,&seconds,sizeof(seconds));
}
int cp32_utime(const char *path,const struct cp32_utimbuf *times)
{
  struct cp32_app_utime_request q;unsigned i;
  if(!api || api->version<25)return io_error(CP32_ENOSYS);
  if(!path)return io_error(CP32_EFAULT);
  for(i=0;i<256 && path[i];i++)q.path[i]=path[i];
  if(i==256)return io_error(CP32_ENAMETOOLONG);
  q.path[i]=0;q.path[255]=0;q.current=times==0;
  q.atime=times ? times->actime:0;q.mtime=times ? times->modtime:0;
  if(q.atime>0x7fffffffU || q.mtime>0x7fffffffU)return io_error(CP32_EINVAL);
  return file_call(CP32_APP_UTIME,0,&q,sizeof(q));
}

int cp32_brk(void *address)
{
  if(!api || api->version<37)return io_error(CP32_ENOSYS);
  return file_call(CP32_APP_BRK,0,address,0);
}

int cp32_fork(void)
{
  int r;
  if(!api || api->version<26 || !api->file)return io_error(CP32_ENOSYS);
  r=api->file(CP32_APP_FORK,0,0,0);
  return r<0 ? io_error(-r):r;
}
int cp32_waitpid(int pid,int *status,unsigned options)
{
  int r;
  if(!api || api->version<26 || !api->file)return io_error(CP32_ENOSYS);
  r=api->file(CP32_APP_WAITPID,pid,status,options);
  return r<0 ? io_error(-r):r;
}

/* MINIX WAIT selects any child and blocks until a status is available. */
int cp32_wait(int *status)
{
  return cp32_waitpid(-1, status, 0);
}

static int credential_call(unsigned operation,int value)
{
  if(!api || api->version<37)return io_error(CP32_ENOSYS);
  return file_call(operation,value,0,0);
}

int cp32_getuid(void)  { return credential_call(CP32_APP_GETUID,0); }
int cp32_geteuid(void) { return credential_call(CP32_APP_GETUID,1); }
int cp32_getgid(void)  { return credential_call(CP32_APP_GETGID,0); }
int cp32_getegid(void) { return credential_call(CP32_APP_GETGID,1); }
int cp32_setuid(int id){ return credential_call(CP32_APP_SETUID,id); }
int cp32_setgid(int id){ return credential_call(CP32_APP_SETGID,id); }

static int group_call(unsigned op)
{
  int r;if(!api || api->version<27 || !api->file)return io_error(CP32_ENOSYS);
  r=api->file(op,0,0,0);return r<0 ? io_error(-r):r;
}
int cp32_getpgrp(void){return group_call(CP32_APP_GETPGRP);}
int cp32_setsid(void){return group_call(CP32_APP_SETSID);}

int cp32_times(struct cp32_app_times *times)
{
  if(!api || api->version<28 || !api->file)return io_error(CP32_ENOSYS);
  if(!times)return io_error(CP32_EFAULT);
  return file_call(CP32_APP_TIMES,0,times,sizeof(*times));
}

unsigned cp32_alarm(unsigned seconds)
{
  if(!api || api->version<37)return (unsigned)io_error(CP32_ENOSYS);
  return (unsigned)file_call(CP32_APP_ALARM,0,0,seconds);
}

int cp32_pause(void)
{
  if(!api || api->version<37)return io_error(CP32_ENOSYS);
  return file_call(CP32_APP_PAUSE,0,0,0);
}

int cp32_sigsuspend(const cp32_sigset_t *mask)
{
  if(!api || api->version<37)return io_error(CP32_ENOSYS);
  if(!mask)return io_error(CP32_EFAULT);
  return file_call(CP32_APP_SIGSUSPEND,0,(void *)mask,sizeof(*mask));
}

int cp32_yield(void)
{
  if(!api || api->version<29 || !api->file)return io_error(CP32_ENOSYS);
  return file_call(CP32_APP_YIELD,0,0,0);
}

int cp32_kill(int pid,int signal)
{
  if(!api || api->version<30 || !api->file)return io_error(CP32_ENOSYS);
  return file_call(CP32_APP_KILL,pid,0,(unsigned)signal);
}

int cp32_sigemptyset(cp32_sigset_t *set)
{
  if (!set) return io_error(CP32_EFAULT);
  *set = 0;
  return 0;
}

int cp32_sigfillset(cp32_sigset_t *set)
{
  if (!set) return io_error(CP32_EFAULT);
  *set = CP32_SIGNAL_MASK;
  return 0;
}

/* Check the number before shifting, including for a negative caller argument. */
static int signal_bit(const cp32_sigset_t *set, int signo)
{
  if (!set) return io_error(CP32_EFAULT);
  if (signo < CP32_SIGHUP || signo > CP32_SIGTERM) return io_error(CP32_EINVAL);
  return (int)CP32_SIGSET(signo);
}

int cp32_sigaddset(cp32_sigset_t *set, int signo)
{
  int bit = signal_bit(set, signo);
  if (bit < 0) return -1;
  *set |= (unsigned)bit;
  return 0;
}

int cp32_sigdelset(cp32_sigset_t *set, int signo)
{
  int bit = signal_bit(set, signo);
  if (bit < 0) return -1;
  *set &= ~(unsigned)bit;
  return 0;
}

int cp32_sigismember(const cp32_sigset_t *set, int signo)
{
  int bit = signal_bit(set, signo);
  if (bit < 0) return -1;
  return (*set & (unsigned)bit) != 0;
}

int cp32_sigprocmask(int how,const unsigned *set,unsigned *old)
{
  int r;
  if(!api || api->version<31 || !api->file)return io_error(CP32_ENOSYS);
  r=file_call(CP32_APP_SIGMASK,set ? how:4,0,set ? *set:0);
  if(r<0)return r;
  if(old)*old=(unsigned)r;
  return 0;
}
int cp32_sigpending(unsigned *set)
{
  int r;
  if(!api || api->version<31 || !api->file)return io_error(CP32_ENOSYS);
  if(!set)return io_error(CP32_EFAULT);
  r=file_call(CP32_APP_SIGPENDING,0,0,0);
  if(r<0)return r;
  *set=(unsigned)r;return 0;
}

int cp32_signal(int signal,unsigned disposition)
{
  if(!api || api->version<32 || !api->file)return io_error(CP32_ENOSYS);
  return file_call(CP32_APP_SIGNAL,signal,0,disposition);
}

int cp32_sigaction(int signo,const struct cp32_sigaction *action,struct cp32_sigaction *previous)
{
  if(!api || api->version<37)return io_error(CP32_ENOSYS);
  return file_call(CP32_APP_SIGACTION,signo,(void *)action,(unsigned)(uintptr_t)previous);
}

int cp32_signal_handler(int signal,cp32_sighandler_t handler)
{
  if(!api || api->version<37 || !api->file)return io_error(CP32_ENOSYS);
  return file_call(CP32_APP_SIGNAL,signal,0,(unsigned)(uintptr_t)handler);
}
