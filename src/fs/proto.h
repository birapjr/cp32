#ifndef FS_PROTO_H
#define FS_PROTO_H
#include "type.h"
struct minix_super;
struct minix_dir;
struct minix_file;
FS_TEXT int minix_abspath(const char *cwd, const char *path, char *out);
FS_TEXT int minix_chdir(disk_reader read, unsigned capacity,
                                  char *cwd, const char *path);
/* Internal descriptor inode view; owned by the single FS client. */
FS_TEXT const struct minix_file *fd_file(int fd);
FS_TEXT int fd_fstat(int fd,struct minix_stat *out);
FS_TEXT int fs_stat_inode(disk_reader,const struct minix_super *,unsigned,struct minix_stat *);
FS_TEXT int fs_truncate_inode(disk_reader,disk_writer,unsigned,unsigned,unsigned);
FS_TEXT int fs_write_inode(disk_reader,disk_writer,const struct minix_super *,unsigned,unsigned,const char *,unsigned);
FS_TEXT int fd_open_mode(disk_reader,disk_writer,unsigned,const char *,unsigned,unsigned);
FS_TEXT int fd_write(int,const char *,unsigned);
/* stadir.c */
FS_TEXT int minix_stat(disk_reader read, unsigned capacity,
    const char *path, struct minix_stat *out);
/* cache.c: single-client clean cache; invalidate before any backing write. */
FS_TEXT void cache_invalidate(void);
FS_TEXT int cache_read(disk_reader read, unsigned capacity,
                                 unsigned offset, char *out, int count);
/* filedes.c: single-client read-only descriptors; not syscall errno ABI. */
FS_TEXT int fd_open(disk_reader read,unsigned capacity,const char *path);
FS_TEXT int fd_close(int fd);
FS_TEXT int fd_mark_exec(int fd);
FS_TEXT int fd_make_pipe(int *readfd,int *writefd);
FS_TEXT int fd_read(int fd,char *out,unsigned count);
/* 1=entry, 0=EOF, negative status; shares the descriptor's byte offset. */
FS_TEXT int fd_readdir(int fd,unsigned *inode,char name[15]);
FS_TEXT int fd_seek(int fd,long offset,int whence,unsigned *position);
/* filedes.c internal sharing primitive; misc.c duplication operations. */
FS_TEXT int fd_share(int source,int target);
FS_TEXT int fd_dup(int fd);
FS_TEXT int fd_dup2(int fd,int target);
/* MINIX descriptor/status controls; flags stored, exec/locking not ported. */
FS_TEXT int fd_fcntl(int fd,int command,long argument);
/* super.c */
FS_TEXT int minix_super_read(disk_reader read, unsigned capacity,
                                       struct minix_super *out);
FS_TEXT int fs_allocated(disk_reader read, unsigned map,
                                   unsigned bit, unsigned swap);
/* utility.c */
FS_TEXT unsigned fs_u16(const unsigned char *p, unsigned swap);
FS_TEXT unsigned fs_u32(const unsigned char *p, unsigned swap);
/* inode.c */
FS_TEXT int fs_open_directory(disk_reader read,
    const struct minix_super *super, unsigned number, struct minix_dir *dir);
FS_TEXT int fs_file_inode(disk_reader read,
    const struct minix_super *super, unsigned number, struct minix_file *file);
/* path.c */
FS_TEXT int fs_resolve_path(disk_reader read, unsigned capacity,
    const char *path, struct minix_super *super, unsigned *number);
/* 1=entry, 0=EOF, negative status=error; name receives a NUL terminator. */
FS_TEXT int minix_root_next(struct minix_dir *dir,
                                      unsigned *inode, char name[15]);
/* open.c */
FS_TEXT int minix_root_open(disk_reader read, unsigned capacity,
                                      struct minix_dir *dir);
FS_TEXT int minix_dir_open(disk_reader read, unsigned capacity,
                                     const char *path, struct minix_dir *dir);
FS_TEXT int minix_file_open(disk_reader read, unsigned capacity,
                                      const char *name, struct minix_file *file);
/* whence: 0=start, 1=current, 2=end; returns 0 or negative status. */
FS_TEXT int minix_file_seek(struct minix_file *file,
                                      long offset, int whence);
FS_TEXT int fs_read_map(struct minix_file *file,
                                  unsigned index, unsigned *zone);
/* Trusted-shell chmod: numeric rwx bits only, no credential enforcement. */
FS_TEXT int minix_chmod(disk_reader,disk_writer,
    unsigned,const char *,unsigned);
/* Rename regular files to unused names in one-block directories. */
FS_TEXT int minix_rename(disk_reader,disk_writer,
    unsigned,const char *,const char *);
/* Empty one-block directories; cwd must identify the current working directory. */
FS_TEXT int minix_rmdir(disk_reader,disk_writer,
    unsigned,const char *,const char *);
FS_TEXT int fd_inode_open(disk_reader,unsigned);
FS_TEXT int fd_defer_unlink(disk_reader,disk_writer,unsigned);
FS_TEXT int fs_reap_inode(disk_reader,disk_writer,const struct minix_super *,unsigned);
/* Unlink regular names; open inodes survive until their final close. */
FS_TEXT int minix_unlink(disk_reader,disk_writer,
    unsigned,const char *);
FS_TEXT int minix_copy(disk_reader,disk_writer,
    unsigned,const char *,const char *);
/* Add a name in an existing parent for a regular inode; no allocation. */
FS_TEXT int minix_link(disk_reader,disk_writer,
    unsigned,const char *,const char *);
FS_TEXT int minix_link_root(disk_reader,disk_writer,
    unsigned,const char *,const char *);
/* Shrink and reclaim direct/single-indirect mappings; synchronous writer.
 * On I/O failure, shorter EOF may be visible and reservations may leak. */
FS_TEXT int minix_truncate(disk_reader,disk_writer,
                                    unsigned,const char *,unsigned);
/* Append 1..64 bytes to non-executable data files, one-block zones,
 * direct/single-indirect growth up to263KiB. Synchronous data before size. */
FS_TEXT int minix_append(disk_reader,disk_writer,
                                  unsigned,const char *,const char *,unsigned);
/* Create directory0755, initialized dot entries and parent link count. */
FS_TEXT int minix_mkdir(disk_reader,disk_writer,
    unsigned,const char *);
/* Create a regular file in an existing one-block parent, absolute/root-relative
 * path. No overwrite; 1..64 bytes; verified synchronous publication. */
FS_TEXT int minix_create(disk_reader,disk_writer,
    unsigned,const char *,const char *,unsigned);
/* Create-only root entry, 1..14-byte name and 0..64 bytes of initial data.
 * One-block zones and existing root directory block; no replacement/growth.
 * Synchronous writer required. Failed writes may leak reserved resources. */
FS_TEXT int minix_create_root(disk_reader,disk_writer,
                                       unsigned,const char *,const char *,unsigned);
/* Privileged maintenance patch: existing non-executable regular file,
 * 1..64 bytes within EOF, split at sector boundaries; no allocation or metadata updates.
 * Writer must complete synchronously; failures can leave media changed. */
FS_TEXT int minix_patch(disk_reader,disk_writer,unsigned,
                                  const char *,unsigned,const char *,unsigned);
/* read.c: up to 64 bytes, zero at EOF, negative status on failure. */
FS_TEXT int minix_file_read(struct minix_file *file,
                                      char *buffer, unsigned count);
FS_TEXT int minix_mkdir_mode(disk_reader,disk_writer,unsigned,const char *,unsigned);
FS_TEXT int fs_resize_inode(disk_reader,disk_writer,unsigned,unsigned,unsigned);
FS_TEXT int fd_truncate(int,unsigned);
FS_TEXT int fs_chmod_inode(disk_reader,disk_writer,const struct minix_super *,unsigned,unsigned);
FS_TEXT int fd_pread(int,char *,unsigned,unsigned);
FS_TEXT int fd_pwrite(int,const char *,unsigned,unsigned);
FS_TEXT int minix_space_read(disk_reader,unsigned,struct minix_space *);

FS_TEXT int minix_move(disk_reader,disk_writer,unsigned,const char *,const char *);
FS_TEXT void fs_time_bind(disk_reader,disk_writer,int (*)(unsigned *));
FS_TEXT int fs_stamp(disk_reader,unsigned char *,unsigned,unsigned);
FS_TEXT int fs_inode_time(disk_reader,const struct minix_super *,unsigned,unsigned);
FS_TEXT int fs_data_time(struct minix_file *,unsigned);
#endif
