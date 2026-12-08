#ifndef CP32_APP_ABI_H
#define CP32_APP_ABI_H
/* Application ABI v37 (earlier prefixes preserved): trusted call0 callbacks,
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
/* Absolute counterpart to the sbrk callback. Optional v37 MM operation.
 * buffer is the requested break address, including the exclusive heap end. */
#define CP32_APP_BRK 56
#define CP32_APP_OPEN 0
#define CP32_APP_READ 1
#define CP32_APP_CLOSE 2
#define CP32_APP_SEEK_SET 3
#define CP32_APP_SEEK_CUR 4
#define CP32_APP_SEEK_END 5
/* v7: fixed-width metadata and directory records, copied by value. */
struct cp32_app_stat {
  unsigned inode,mode,links,uid,gid,size,atime,mtime,ctime;
};
struct cp32_app_dirent {unsigned inode;char name[16];};
struct cp32_app_stat_request {char path[256];struct cp32_app_stat info;};
#define CP32_APP_FSTAT 6
#define CP32_APP_READDIR 7
#define CP32_APP_OPENDIR 8
#define CP32_APP_STAT 9
/* v8 exec: bounded NUL-separated argv, copied before replacing the image. */
struct cp32_app_exec_request {char path[256],args[256];unsigned argc;};
#define CP32_APP_EXEC 10
/* Optional v37 execve preserves the legacy path/argument layout and adds a
 * distinct NUL-separated environment. Empty strings and duplicate keys survive. */
#define CP32_APP_EXECVE 58
#define CP32_APP_EXEC_ENVC_MAX 8
struct cp32_app_execve_request {
  struct cp32_app_exec_request program;
  char env[128];
  unsigned envc;
};
/* v9 keeps the service-table prefix; operations use fixed-width records. */
struct cp32_app_open_request {char path[256];unsigned flags,mode;};
#define CP32_APP_OPEN_MODE 11
#define CP32_APP_WRITE 12
#define CP32_APP_DUP 13
/* v10: process-local cwd, umask and descriptor flags. */
#define CP32_APP_CHDIR 14
#define CP32_APP_GETCWD 15
#define CP32_APP_UMASK 16
#define CP32_APP_GETFD 17
#define CP32_APP_SETFD 18
#define CP32_APP_GETFL 19
#define CP32_APP_SETFL 20
#define CP32_APP_UNLINK 21
/* v12: mkdir uses open_request path/mode; flags must be zero. */
#define CP32_APP_MKDIR 22
/* v13: two bounded paths for regular-file hard links. */
struct cp32_app_link_request {char source[256],destination[256];};
#define CP32_APP_LINK 23
/* v14: chmod uses open_request path/mode, flags zero; rwx bits only. */
#define CP32_APP_CHMOD 24
#define CP32_APP_RMDIR 25 /* v15: terminated path, like unlink */
/* v16: same two-path record as link; regular files, no replacement. */
#define CP32_APP_RENAME_NOREPLACE 26
#define CP32_APP_FTRUNCATE 27 /* v17: fd and nonnegative byte length */
#define CP32_APP_DUP2 28 /* v18: source fd, target in argument; file slots only */
#define CP32_APP_DUPFD 29 /* v19: fd, minimum local descriptor in argument */
#define CP32_APP_FCHMOD 30 /* v20: fd, rwx mode in argument */
/* v21: positional transfers, at most64 bytes per request. */
struct cp32_app_position_request {unsigned offset,count;char data[64];};
#define CP32_APP_PREAD 31
#define CP32_APP_PWRITE 32
struct cp32_app_fsinfo {unsigned zone_size,zones,free_zones,inodes,free_inodes,name_max;};
#define CP32_APP_FSINFO 33 /* v22: sole mounted volume allocation counts */
#define CP32_APP_FILE_MAX 4

#define CP32_APP_RENAME 34 /* v23: replacement and directory moves */
/* v24: explicit device completion; no pointer payload. */
#define CP32_APP_SYNC 35
#define CP32_APP_FSYNC 36
/* v25: seconds since Unix epoch, range 0..INT32_MAX. */
#define CP32_APP_TIME 37
#define CP32_APP_STIME 38
#define CP32_APP_UTIME 39
struct cp32_app_utime_request {char path[256];unsigned atime,mtime,current;};
struct cp32_utimbuf {unsigned actime,modtime;};
/* v26: child-first private-image fork; one outstanding child. */
#define CP32_APP_FORK 40
#define CP32_APP_WAITPID 41
/* MINIX default fault signals; wait status carries these in the low7 bits. */
#define CP32_SIGILL 4
#define CP32_SIGFPE 8
#define CP32_SIGKILL 9
#define CP32_SIGTERM 15
#define CP32_SIGBUS 10
#define CP32_SIGSEGV 11
/* v27: MINIX group identity/session leader and group-selecting waitpid. */
#define CP32_APP_GETPGRP 42
#define CP32_APP_SETSID 43
/* v28: modulo-2^32 ticks at60Hz; copied atomically, no wall-clock epoch. */
#define CP32_APP_TIMES 44
/* v29: cooperative first-level parent/child image exchange. */
#define CP32_APP_YIELD 45
#define CP32_CLK_TCK 60U
struct cp32_app_times {unsigned user,system,children_user,children_system,uptime;};

/* v30: positive PID, signal0 probe or SIGKILL/SIGTERM default termination. */
#define CP32_APP_KILL 46
/* v31: SIGTERM masking/pending; SIGKILL cannot be blocked. */
#define CP32_APP_SIGMASK 47
#define CP32_APP_SIGPENDING 48
#define CP32_SIG_BLOCK 0
#define CP32_SIG_UNBLOCK 1
#define CP32_SIG_SETMASK 2
#define CP32_SIGTERM_MASK (1U<<14)
#define CP32_SIGKILL_MASK (1U<<8)
/* v32: SIGTERM default/ignore only; no user handler addresses. */
#define CP32_APP_SIGNAL 49
#define CP32_SIG_DFL 0U
#define CP32_SIG_IGN 1U
/* Image-specific suite handshake: reject stale on-card hello test lists. */
#define CP32_HELLO_TEST_REQUEST 204
/* v33: MINIX2 signals1..15, default/ignore and independent masks. */
#define CP32_SIGHUP 1
#define CP32_SIGINT 2
#define CP32_SIGQUIT 3
#define CP32_SIGTRAP 5
#define CP32_SIGABRT 6
#define CP32_SIGEMT 7
#define CP32_SIGUSR1 10
#define CP32_SIGUSR2 12
#define CP32_SIGPIPE 13
#define CP32_SIGALRM 14
#define CP32_SIGSET(sig) (1U<<((sig)-1))
#define CP32_SIGNAL_MASK 0x7fffU
/* v35 removes the two-level fork cap; slots and MM allocation bound depth. */
/* v34 extends KILL selectors to application groups and saved ancestors. */
/* v37: independently scheduled processes and validated signal return. */
#define CP32_APP_SIGRETURN 50
/* Optional v37 operations. fd selects the real (0) or effective (1) ID.
 * Earlier v37 kernels reply ENOSYS to these operations. */
#define CP32_APP_GETUID 51
#define CP32_APP_GETGID 52
/* MM sets both IDs. fd supplies the new unsigned 16-bit value. */
#define CP32_APP_SETUID 61
#define CP32_APP_CHROOT 63 /* FS: current process root directory. */
#define CP32_APP_SETGID 62
#define CP32_APP_PAUSE 53 /* MM waits for signal delivery, then replies EINTR. */
#define CP32_APP_SIGSUSPEND 54 /* pointer to one unsigned temporary signal mask */
#define CP32_APP_ALARM 55 /* arg is seconds, return whole seconds remaining. */
#define CP32_APP_REBOOT 67 /* mode in fd, no payload; privileged FS barrier */
#define CP32_RBT_REBOOT 1 /* MINIX RBT_REBOOT */
/* The CP32 terminal accepts the native MINIX requests below. The file callback
 * carries fd, a record pointer and the request number. */
#define CP32_APP_IOCTL 64
/* Optional services under the stable v37 entry table. Probe with zero arguments. */
#define CP32_APP_FD_CAPS 65
#define CP32_CAP_STDFD 1U
#define CP32_TCGETS 0x5408U
#define CP32_TCSETS 0x5409U
#define CP32_TIOCGWINSZ 0x5410U
struct cp32_termios {
  unsigned c_iflag,c_oflag,c_cflag,c_lflag,c_ispeed,c_ospeed;
  unsigned char c_cc[14];
};
struct cp32_winsize {unsigned short ws_row,ws_col,ws_xpixel,ws_ypixel;};

/* The MM action ABI implements the two delivery flags used by MINIX 2.
 * ONSTACK, RESTART, SIGINFO, NOCLDWAIT and NOCLDSTOP return EINVAL. */
#define CP32_APP_CHOWN 60 /* FS: owner in fd, path in buffer, group in argument. */
#define CP32_APP_ALL_MODES 06777U /* MINIX V2 S_ISUID, S_ISGID and rwx */
#define CP32_APP_ACCESS 59 /* FS: real IDs, mode and bounded NUL-terminated path. */
#define CP32_APP_SIGACTION 57
#define CP32_SA_RESETHAND 0x0002U
#define CP32_SA_NODEFER   0x0004U
typedef void (*cp32_sighandler_t)(int);
struct cp32_sigaction {
  cp32_sighandler_t handler;
  unsigned mask,flags;
};
#endif
