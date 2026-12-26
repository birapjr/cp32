#ifndef APP_IO_H
#define APP_IO_H
#include "../hello/abi.h"
/* Bootstrap standard streams: fd 0 reads console; 1/2 write console.
 * ABI v9 supplies readable/writable file descriptors 3..6. Errors set application-local cp32_errno. Return bytes transferred or -1; zero
 * count is a no-op for a valid stream. Read may return at most 64 bytes.
 * Writes collect short transfers and return progress if a later call fails. */
/* Positive MINIX error numbers; scoped names avoid kernel _SIGN macros.
 * Success/EOF does not clear the previous error. Single-threaded runtime. */
/* Return0 with a complete snapshot, or -1 with cp32_errno. */
int times(struct cp32_app_times *times);
int getpgrp(void);
int setsid(void);
int yield(void);
/* Positive PID, 0 caller group, -1 all applications, -pgrp.
 * Delivery is asynchronous at safe user returns; kernel services excluded. */
int kill(int pid,int signal);
typedef unsigned cp32_sigset_t;
int sigemptyset(cp32_sigset_t *set);
int sigfillset(cp32_sigset_t *set);
int sigaddset(cp32_sigset_t *set, int signo);
int sigdelset(cp32_sigset_t *set, int signo);
int sigismember(const cp32_sigset_t *set, int signo);
int sigprocmask(int how,const unsigned *set,unsigned *old);
int sigpending(unsigned *set);
/* Returns previous disposition/address, or -1; signals1..15.
 * SIGKILL cannot change disposition. */
int signal(int signal,unsigned disposition);
/* v37: return previous disposition/address, or -1 with errno. */
typedef void (*cp32_sighandler_t)(int);
int signal_handler(int signal,cp32_sighandler_t handler);
int fork(void);
int wait(int *status);
int waitpid(int pid,int *status,unsigned options);
#define WNOHANG 1
#define WIFEXITED(s) (((s)&0xff)==0)
#define WEXITSTATUS(s) (((s)>>8)&0xff)
#define WIFSIGNALED(s) (((s)&0x7f)!=0 && ((s)&0x7f)!=0x7f)
#define WTERMSIG(s) ((s)&0x7f)
#define ERANGE 34
#define F_DUPFD 0 /* lowest free file slot >= minimum, skipping 0..2 */
#define F_GETFD 1
#define F_SETFD 2
#define F_GETFL 3
#define F_SETFL 4
#define FD_CLOEXEC 1
#define O_NONBLOCK 04000
/* Regular files only; occupied destinations are never replaced. */
int rename_noreplace(const char *source,const char *destination);
int link(const char *source,const char *destination);
/* chmod accepts rwx bits 0000..0777; umask does not apply. */
int chmod(const char *path,unsigned mode);
int mkdir(const char *path,unsigned mode);
/* Explicit offsets leave shared position unchanged; pwrite ignores APPEND. */
int pread(int fd,void *buffer,unsigned count,int offset);
int pwrite(int fd,const void *buffer,unsigned count,int offset);
int fsinfo(struct cp32_app_fsinfo *info);
int fchmod(int fd,unsigned mode);
int ftruncate(int fd,int length);
int rmdir(const char *path);
int unlink(const char *path);
int chdir(const char *path);
char *getcwd(char *buffer,unsigned size);
int umask(unsigned mask);
int fcntl(int fd,int command,unsigned argument);
#define EEXIST 17
#define ENOSPC 28
#define EFBIG 27
#define EROFS 30
#define EMLINK 31
#define EBUSY 16
#define ENOTEMPTY 39
#define O_RDONLY 0
#define O_WRONLY 1
#define O_RDWR 2
#define O_CREAT 00100
#define O_EXCL 00200
#define O_TRUNC 01000
#define O_APPEND 02000
#define E2BIG 7
#define ENOEXEC 8
#define ENOMEM 12
#define ENOENT 2
#define EACCES 13
#define ENOTDIR 20
#define EISDIR 21
#define EMFILE 24
#define ENAMETOOLONG 36
#define ENOSYS 38
#define ESPIPE 29
#define EPERM 1
#define EIO 5
#define EINTR 4
#define ECHILD 10
#define ESRCH 3
#define EAGAIN 11
#define EBADF 9
#define EFAULT 14
#define EINVAL 22
extern int cp32_errno;
int io_init(const struct cp32_app_services *services);
int getuid(void);
int geteuid(void);
int getgid(void);
int getegid(void);
int setuid(unsigned uid);
int setgid(unsigned gid);
/* open retains read-only compatibility; open_flags/creat select
 * v9 access/create/exclusive/truncate/append behavior. dup shares offsets.
 * Paths resolve against the calling process's cwd, inherited at fork.
 * Seek offsets/results use signed 32-bit bytes; whence 0=start,1=current,2=end.
 * Only application file descriptors can be closed; exit closes any leftovers. */
/* v8: successful exec never returns; failure preserves image and handles.
 * Up to nine argv entries including argv[0], 256 bytes total. Fixed initial
 * HOME/PATH/USER environment is recreated; this is not general execve. */
int execv(const char *path,const char *const argv[]);
int open(const char *path);
int open_flags(const char *path,unsigned flags,unsigned mode);
int creat(const char *path,unsigned mode);
int dup(int fd);
int pipe(int fds[2]);
/* Select a file slot 3..6; standard streams are not descriptor-backed yet. */
int dup2(int source,int target);
/* v7: opendir returns an owned fd; readdir returns 1/0/-1 for entry/EOF/error.
 * Records are unchanged on EOF/error. Close directories with close;
 * lseek(fd,0,0) rewinds. stat does not consume a descriptor. */
int opendir(const char *path);
int readdir(int fd,struct cp32_app_dirent *entry);
int fstat(int fd,struct cp32_app_stat *info);
int stat(const char *path,struct cp32_app_stat *info);
int close(int fd);
int lseek(int fd,int offset,int whence);
int read(int fd,void *buffer,unsigned count);
int write(int fd,const void *buffer,unsigned count);
/* NUL-terminated line fragment, retaining newline; at most capacity-1 bytes.
 * Capacity must be >=2. Returns length, 0 at EOF, -1 on error (partial text
 * remains terminated). No read-ahead: excess input remains available. */
int readline(char *buffer,unsigned capacity);

int time(unsigned *seconds);
int stime(unsigned seconds);
int utime(const char *path,const struct cp32_utimbuf *times);
int sync(void);
int fsync(int fd);
int rename(const char *,const char *);
#endif
