#ifndef FS_CONST_H
#define FS_CONST_H
/* CP32 helper status codes, not the final MINIX syscall errno ABI. */
#define SUPER_OK 0
#define SUPER_ABSENT 1
#define SUPER_UNSUPPORTED 2
#define SUPER_INVALID 3
#define SUPER_IO 4
#define FILE_NOT_FOUND 5
#define FILE_IS_DIR 6
#define FILE_NAME 7
#define FILE_NOT_DIR 8
#define FILE_ACCESS 15
#define FILE_BIG 16
#define FILE_READONLY 17
#define FILE_LINK_LIMIT 18
#define OPEN_MAX 8
#define FILE_BAD_FD 9
#define FILE_LIMIT 10
#define FILE_EXISTS 11
#define FILE_NOSPACE 12
#define FILE_BUSY 13
#define FILE_NOT_EMPTY 14
#define MINIX_PATH_MAX 255
/* MINIX 2.0 include/fcntl.h values; helper API, not a user syscall ABI. */
#define F_DUPFD 0
#define F_GETFD 1
#define F_SETFD 2
#define F_GETFL 3
#define F_SETFL 4
#define F_GETLK 5
#define F_SETLK 6
#define F_SETLKW 7
#define FD_CLOEXEC 1
#define O_RDONLY 0
#define O_WRONLY 1
#define O_RDWR 2
#define O_ACCMODE 3
#define O_CREAT 00100
#define O_EXCL 00200
#define O_TRUNC 01000
#define O_APPEND 02000
#define O_NONBLOCK 04000
#endif
