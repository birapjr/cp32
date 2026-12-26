#ifndef APP_ABI_H
#define APP_ABI_H
/* Application ABI v38 (earlier prefixes preserved): trusted call0 callbacks,
 * no hardware privilege boundary.
 * Loader supplies this table in a2; stack is built by cp32_exec_stack.
 * write returns bytes written or a negative error; exit must not return.
 * MM owns independently scheduled process images and lifecycle IPC.
 * v2 appends getpid; v3 appends getppid after the v2 fields. */
struct cp32_app_services {
  unsigned version;
  int (*write)(const char *,unsigned);
  void (*exit)(int);
  int (*getpid)(void);
  int (*getppid)(void); /* parent PID; INIT is PID1 after orphan adoption */
  void *(*sbrk)(int); /* v4: old break, or (void *)-1; zero-filled growth */
  int (*read)(char *,unsigned); /* v5: canonical console input, at most 64 bytes */
  /* v6: file operations return a value or negative MINIX errno. */
  int (*file)(unsigned operation,int fd,void *buffer,unsigned argument);
};
#define APP_OPEN 0
#define APP_READ 1
#define APP_CLOSE 2
#define APP_SEEK_SET 3
#define APP_SEEK_CUR 4
#define APP_SEEK_END 5
/* v7: fixed-width metadata and directory records, copied by value. */
struct cp32_app_stat {
  unsigned inode,mode,links,uid,gid,size,atime,mtime,ctime;
};
struct cp32_app_dirent {unsigned inode;char name[16];};
struct cp32_app_stat_request {char path[256];struct cp32_app_stat info;};
#define APP_FSTAT 6
#define APP_READDIR 7
#define APP_OPENDIR 8
#define APP_STAT 9
/* v8 exec: bounded NUL-separated argv, copied before replacing the image. */
struct cp32_app_exec_request {char path[256],args[256];unsigned argc;};
#define APP_EXEC 10
/* v9 keeps the service-table prefix; operations use fixed-width records. */
struct cp32_app_open_request {char path[256];unsigned flags,mode;};
#define APP_OPEN_MODE 11
#define APP_WRITE 12
#define APP_DUP 13
/* v10: process-local cwd, umask and descriptor flags. */
#define APP_CHDIR 14
#define APP_GETCWD 15
#define APP_UMASK 16
#define APP_GETFD 17
#define APP_SETFD 18
#define APP_GETFL 19
#define APP_SETFL 20
#define APP_UNLINK 21
/* v12: mkdir uses open_request path/mode; flags must be zero. */
#define APP_MKDIR 22
/* v13: two bounded paths for regular-file hard links. */
struct cp32_app_link_request {char source[256],destination[256];};
#define APP_LINK 23
/* v14: chmod uses open_request path/mode, flags zero; rwx bits only. */
#define APP_CHMOD 24
#define APP_RMDIR 25 /* v15: terminated path, like unlink */
/* v16: same two-path record as link; regular files, no replacement. */
#define APP_RENAME_NOREPLACE 26
#define APP_FTRUNCATE 27 /* v17: fd and nonnegative byte length */
#define APP_DUP2 28 /* v18: source fd, target in argument; file slots only */
#define APP_DUPFD 29 /* v19: fd, minimum local descriptor in argument */
#define APP_FCHMOD 30 /* v20: fd, rwx mode in argument */
/* v21: positional transfers, at most64 bytes per request. */
struct cp32_app_position_request {unsigned offset,count;char data[64];};
#define APP_PREAD 31
#define APP_PWRITE 32
struct cp32_app_fsinfo {unsigned zone_size,zones,free_zones,inodes,free_inodes,name_max;};
#define APP_FSINFO 33 /* v22: sole mounted volume allocation counts */
#define APP_FILE_MAX 4
/* v38: anonymous in-memory pipe pair, returned as application fds. */
#define APP_PIPE 66
struct cp32_app_pipe_request {int fds[2];};

#define APP_RENAME 34 /* v23: replacement and directory moves */
/* v24: explicit device completion; no pointer payload. */
#define APP_SYNC 35
#define APP_FSYNC 36
/* v25: seconds since Unix epoch, range 0..INT32_MAX. */
#define APP_TIME 37
#define APP_STIME 38
#define APP_UTIME 39
struct cp32_app_utime_request {char path[256];unsigned atime,mtime,current;};
struct cp32_utimbuf {unsigned actime,modtime;};
/* v26: child-first private-image fork; one outstanding child. */
#define APP_FORK 40
#define APP_WAITPID 41
/* MINIX default fault signals; wait status carries these in the low7 bits. */
#define SIGILL 4
#define SIGFPE 8
#define SIGKILL 9
#define SIGTERM 15
#define SIGBUS 10
#define SIGSEGV 11
/* v27: MINIX group identity/session leader and group-selecting waitpid. */
#define APP_GETPGRP 42
#define APP_SETSID 43
/* v28: modulo-2^32 ticks at60Hz; copied atomically, no wall-clock epoch. */
#define APP_TIMES 44
/* v29: cooperative first-level parent/child image exchange. */
#define APP_YIELD 45
#define CLK_TCK 60U
struct cp32_app_times {unsigned user,system,children_user,children_system,uptime;};

/* v30: positive PID, signal0 probe or SIGKILL/SIGTERM default termination. */
#define APP_KILL 46
/* v31: SIGTERM masking/pending; SIGKILL cannot be blocked. */
#define APP_SIGMASK 47
#define APP_SIGPENDING 48
#define SIG_BLOCK 0
#define SIG_UNBLOCK 1
#define SIG_SETMASK 2
#define SIGTERM_MASK (1U<<14)
#define SIGKILL_MASK (1U<<8)
/* v32: SIGTERM default/ignore only; no user handler addresses. */
#define APP_SIGNAL 49
#define SIG_DFL 0U
#define SIG_IGN 1U
/* Image-specific suite handshake: reject stale on-card hello test lists. */
#define HELLO_TEST_REQUEST 204
/* v33: MINIX2 signals1..15, default/ignore and independent masks. */
#define SIGHUP 1
#define SIGINT 2
#define SIGQUIT 3
#define SIGTRAP 5
#define SIGABRT 6
#define SIGEMT 7
#define SIGUSR1 10
#define SIGUSR2 12
#define SIGPIPE 13
#define SIGALRM 14
#define SIGSET(sig) (1U<<((sig)-1))
#define SIGNAL_MASK 0x7fffU
/* v35 removes the two-level fork cap; slots and MM allocation bound depth. */
/* v34 extends KILL selectors to application groups and saved ancestors. */
/* v37: independently scheduled processes and validated signal return. */
#define APP_SIGRETURN 50
#define APP_GETUID 51
#define APP_GETEUID 52
#define APP_GETGID 53
#define APP_GETEGID 54
#define APP_SETUID 55
#define APP_SETGID 56
#endif
