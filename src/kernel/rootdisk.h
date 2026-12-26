#ifndef ROOTDISK_H
#define ROOTDISK_H
#include "ramdisk.h" /* shared placement annotation; legacy optional backend */
#ifndef ROOT_RAM
#define ROOT_RAM 0
#endif
#if ROOT_RAM
#define root_init minix_demo_init
#define root_capacity ramdisk_capacity
#define root_read ramdisk_read_bytes
#define root_write ramdisk_write_bytes
#define root_writable() 1
#define root_sync() (root_capacity() ? 0 : -1)
#define ROOT_NAME "ram"
#else
#define ROOT_NAME "sd"
IRAM_EXT int root_sync(void);
IRAM_EXT int root_writable(void);
IRAM_EXT int root_init(void);
IRAM_EXT unsigned root_capacity(void);
IRAM_EXT int root_read(unsigned,void *,unsigned);
IRAM_EXT int root_write(unsigned,const void *,unsigned);
#endif
#endif
