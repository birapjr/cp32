#ifndef RAMDISK_H
#define RAMDISK_H

#define RAMDISK_SECTOR_SIZE 512
#define RAMDISK_SECTORS 128
#ifndef IRAM_EXT
#if defined(__XTENSA__)
#define IRAM_EXT __attribute__((section(".iram_ext.text")))
#else
#define IRAM_EXT
#endif
#endif

IRAM_EXT int ramdisk_read(unsigned sector, void *buffer);
IRAM_EXT int ramdisk_write(unsigned sector, const void *buffer);
IRAM_EXT void ramdisk_reset(void);
IRAM_EXT unsigned ramdisk_sector_size(void);
IRAM_EXT unsigned ramdisk_sector_count(void);
IRAM_EXT unsigned ramdisk_capacity(void);
IRAM_EXT int ramdisk_read_bytes(unsigned offset, void *buffer, unsigned length);
IRAM_EXT int ramdisk_write_bytes(unsigned offset, const void *buffer, unsigned length);
IRAM_EXT int ramdisk_checksum(unsigned offset, unsigned length, unsigned *checksum);
IRAM_EXT int ramdisk_format(void);
IRAM_EXT int ramdisk_is_formatted(void);
IRAM_EXT int minix_demo_init(void);

#endif
