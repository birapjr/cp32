#ifndef FPROC_H
#define FPROC_H
#include "fs.h"
#include <stdint.h>
#define FPROC_FDS 4
/* MINIX fproc: client-owned namespace, separate from shared open descriptions.
 * Root is inode1 on the sole mounted volume; chroot/credentials are not exposed.
 * A zero PID is an inactive record. Slots are bound by the process lifecycle,
 * never selected by an application-provided PID. */
struct cp32_fproc {
  struct cp32_fork_state *lifecycle; /* kernel continuation, bound after clone */
  struct cp32_fproc *suspended; /* next saved ancestor; active records use NULL */
  unsigned pid;
  unsigned short root_inode,uid,euid,gid,egid,mask; /* MINIX V2 widths */
  char cwd[256];
  int fds[FPROC_FDS]; /* backend descriptor+1, zero is closed */
  unsigned cloexec;
  int input; /* inherited input backend descriptor+1; zero means console */
};
/* Suspended fork-parent chain, owned by the serialized FS broker. */
extern struct cp32_fproc *cp32_fproc_suspended;
FS_TEXT int fproc_clone(struct cp32_fproc *,const struct cp32_fproc *,unsigned);
FS_TEXT void fproc_exit(struct cp32_fproc *);
FS_TEXT void fproc_exec(struct cp32_fproc *);
FS_TEXT int fproc_chdir(struct cp32_fproc *,cp32_disk_reader,unsigned,const char *);
FS_TEXT int fproc_flags(struct cp32_fproc *,int,int,unsigned);
FS_TEXT int fproc_file(struct cp32_fproc *,cp32_disk_reader,cp32_disk_writer,unsigned,unsigned,int,void *,unsigned);
FS_TEXT int fs_errno(int);
FS_TEXT int fproc_exec_open(struct cp32_fproc *,cp32_disk_reader,unsigned,const char *,unsigned *);
FS_TEXT int fproc_validate(unsigned,char *,unsigned,uintptr_t,uintptr_t);
FS_TEXT int fproc_rmdir(struct cp32_fproc *,const struct cp32_fproc *,cp32_disk_reader,cp32_disk_writer,unsigned,const char *);
FS_TEXT int fproc_dup2(struct cp32_fproc *,int,int);
FS_TEXT int fproc_dupfd(struct cp32_fproc *,int,unsigned);
FS_TEXT int fproc_move(struct cp32_fproc *,struct cp32_fproc *,char *,cp32_disk_reader,cp32_disk_writer,unsigned,const char *,const char *);
FS_TEXT int fproc_utime(struct cp32_fproc *,cp32_disk_reader,cp32_disk_writer,unsigned,const char *,unsigned,unsigned,unsigned,int);
#endif
