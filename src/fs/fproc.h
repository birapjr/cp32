#ifndef CP32_FPROC_H
#define CP32_FPROC_H
#include "fs.h"
#include <stdint.h>
#define CP32_FPROC_FDS 7
/* Positive slots hold backend inode descriptors plus one. The shell opens
 * three independent terminal descriptions at boot and passes them to children. */
#define CP32_TTY_INPUT (-1)
#define CP32_TTY_OUTPUT (-2)
#define CP32_TTY_ERROR (-3)
#define CP32_STANDARD_FDS {CP32_TTY_INPUT,CP32_TTY_OUTPUT,CP32_TTY_ERROR}
/* MINIX fproc: client-owned namespace, separate from shared open descriptions.
 * Root and cwd hold V2 directory inode numbers on the sole mounted volume.
 * A zero PID is an inactive record. Slots are bound by the process lifecycle,
 * never selected by an application-provided PID. */
struct cp32_fproc {
  struct cp32_fork_state *lifecycle; /* kernel continuation, bound after clone */
  struct cp32_fproc *suspended; /* next saved ancestor; active records use NULL */
  unsigned pid;
  unsigned short root_inode,cwd_inode,uid,euid,gid,egid,mask; /* MINIX V2 widths */
  int fds[CP32_FPROC_FDS]; /* boot TTY < 0, closed == 0, inode descriptor+1 > 0 */
  unsigned cloexec;
};
/* Only the administrative shell caches display paths and supports cd -. */
struct cp32_fs_shell_paths {char cwd[256],previous[256];};
/* Suspended fork-parent chain, owned by the serialized FS broker. */
extern struct cp32_fproc *cp32_fproc_suspended;
CP32_FS_TEXT int cp32_fproc_dir_busy(unsigned,const struct cp32_fproc *,const struct cp32_fproc *);
CP32_FS_TEXT int cp32_fproc_clone(struct cp32_fproc *,const struct cp32_fproc *,unsigned);
CP32_FS_TEXT void cp32_fproc_exit(struct cp32_fproc *);
CP32_FS_TEXT void cp32_fproc_exec(struct cp32_fproc *);
CP32_FS_TEXT int cp32_fproc_chdir(struct cp32_fproc *,cp32_disk_reader,unsigned,const char *);
CP32_FS_TEXT int cp32_fproc_handle(const struct cp32_fproc *,int);
CP32_FS_TEXT int cp32_fproc_close(struct cp32_fproc *,int);
CP32_FS_TEXT int cp32_fproc_tty(const struct cp32_fproc *,int);
CP32_FS_TEXT int cp32_fproc_chroot(struct cp32_fproc *,cp32_disk_reader,unsigned,const char *);
CP32_FS_TEXT int cp32_fs_move_display(cp32_disk_reader,cp32_disk_writer,unsigned,
    const struct cp32_fs_target *,const struct cp32_fs_target *,struct cp32_fs_shell_paths *);
CP32_FS_TEXT int cp32_fproc_flags(struct cp32_fproc *,int,int,unsigned);
CP32_FS_TEXT int cp32_fproc_file(struct cp32_fproc *,cp32_disk_reader,cp32_disk_writer,unsigned,unsigned,int,void *,unsigned);
CP32_FS_TEXT int cp32_fs_errno(int);
CP32_FS_TEXT int cp32_fproc_namespace_op(unsigned);
CP32_FS_TEXT int cp32_fproc_namespace(struct cp32_fproc *,struct cp32_fproc *,struct cp32_fs_shell_paths *,
    cp32_disk_reader,cp32_disk_writer,unsigned,unsigned,void *);
CP32_FS_TEXT int cp32_fproc_exec_open(struct cp32_fproc *,cp32_disk_reader,unsigned,const char *,struct cp32_exec_file *);
CP32_FS_TEXT int cp32_fproc_validate(unsigned,char *,unsigned,uintptr_t,uintptr_t);
CP32_FS_TEXT int cp32_fproc_rmdir(struct cp32_fproc *,const struct cp32_fproc *,cp32_disk_reader,cp32_disk_writer,unsigned,const char *);
CP32_FS_TEXT int cp32_fproc_dup2(struct cp32_fproc *,int,int);
CP32_FS_TEXT int cp32_fproc_dupfd(struct cp32_fproc *,int,unsigned);
CP32_FS_TEXT int cp32_fproc_move(struct cp32_fproc *,struct cp32_fproc *,struct cp32_fs_shell_paths *,cp32_disk_reader,cp32_disk_writer,unsigned,const char *,const char *);
CP32_FS_TEXT int cp32_fproc_utime(struct cp32_fproc *,cp32_disk_reader,cp32_disk_writer,unsigned,const char *,unsigned,unsigned,unsigned,int);
#endif
