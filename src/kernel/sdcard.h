#ifndef SDCARD_H
#define SDCARD_H
#include "../drivers/sd_spi.h"
IRAM_EXT int sdcard_init(void);
IRAM_EXT uint64_t sdcard_sectors(void);
IRAM_EXT int sdcard_read(uint32_t,unsigned char *);
IRAM_EXT int sdcard_write(uint32_t,const unsigned char *);
IRAM_EXT int sdcard_sync(void);
#endif
