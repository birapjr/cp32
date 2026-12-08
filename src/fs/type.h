#ifndef CP32_FS_TYPE_H
#define CP32_FS_TYPE_H
/* Credentials supplied by the FS caller for a permission-aware path walk. */
struct cp32_fs_credentials {unsigned uid,gid;};
/* Snapshot of the regular inode FS actually opened for this image. */
struct cp32_exec_file {unsigned size;unsigned short mode,uid,gid;};
/* A positive parent binds a leaf name to that directory inode. Trusted
 * volume tools use parent zero to resolve an ordinary volume-root path. */
struct cp32_fs_target {const char *name;unsigned parent;};
/* Byte-oriented device reader: count/error result, offsets in bytes. */
typedef int (*cp32_disk_reader)(unsigned offset, char *buffer, int count);
typedef int (*cp32_disk_writer)(unsigned offset, const char *buffer, int count);
/* The linker places filesystem object function sections in extended internal IRAM.
 * Keep functions separate so --gc-sections can discard unreachable code. */
#ifndef CP32_IRAM_EXT
#if defined(__XTENSA__)
#define CP32_IRAM_EXT __attribute__((section(".iram_ext.text")))
#else
#define CP32_IRAM_EXT
#endif
#endif
#define CP32_FS_TEXT
struct cp32_minix_space {unsigned zone_size,zones,free_zones,inodes,free_inodes,name_max;};
/* Bounded metadata result; not the complete MINIX struct stat ABI. */
struct cp32_minix_stat {
  unsigned inode, mode, links, uid, gid, size, atime, mtime, ctime;
};
#endif
