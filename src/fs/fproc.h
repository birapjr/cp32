#ifndef FPROC_H
#define FPROC_H
#include "fs.h"
#include <stdint.h>
#define FPROC_FDS 4
/* MINIX fproc: client-owned namespace, separate from shared open descriptions.
 * Root is inode1 on the sole mounted volume; chroot/credentials are not exposed.
 * A zero PID is an inactive record. Slots are bound by the process lifecycle,
 * never selected by an application-provided PID. */
struct fproc {
  struct fork_state *lifecycle; /* kernel continuation, bound after clone */
  struct fproc *suspended; /* next saved ancestor; active records use NULL */
  unsigned pid;
  unsigned short root_inode,uid,euid,gid,egid,mask; /* MINIX V2 widths */
  char cwd[256];
  int fds[FPROC_FDS]; /* backend descriptor+1, zero is closed */
  unsigned cloexec;
  int input; /* inherited input backend descriptor+1; zero means console */
};
/* Suspended fork-parent chain, owned by the serialized FS broker. */
extern struct fproc *fproc_suspended;
FS_TEXT int fproc_clone(struct fproc *,const struct fproc *,unsigned);
FS_TEXT void fproc_exit(struct fproc *);
FS_TEXT void fproc_exec(struct fproc *);
FS_TEXT int fproc_chdir(struct fproc *,disk_reader,unsigned,const char *);
FS_TEXT int fproc_flags(struct fproc *,int,int,unsigned);
FS_TEXT int fproc_file(struct fproc *,disk_reader,disk_writer,unsigned,unsigned,int,void *,unsigned);
FS_TEXT int fs_errno(int);
FS_TEXT int fproc_exec_open(struct fproc *,disk_reader,unsigned,const char *,unsigned *);
FS_TEXT int fproc_validate(unsigned,char *,unsigned,uintptr_t,uintptr_t);
FS_TEXT int fproc_rmdir(struct fproc *,const struct fproc *,disk_reader,disk_writer,unsigned,const char *);
FS_TEXT int fproc_dup2(struct fproc *,int,int);
FS_TEXT int fproc_dupfd(struct fproc *,int,unsigned);
FS_TEXT int fproc_move(struct fproc *,struct fproc *,char *,disk_reader,disk_writer,unsigned,const char *,const char *);
FS_TEXT int fproc_utime(struct fproc *,disk_reader,disk_writer,unsigned,const char *,unsigned,unsigned,unsigned,int);
#endif
