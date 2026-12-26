#ifndef SD_SPI_H
#define SD_SPI_H
#include <stdint.h>
#ifndef IRAM_EXT
#ifdef __XTENSA__
#define IRAM_EXT __attribute__((section(".iram_ext.text")))
#else
#define IRAM_EXT
#endif
#endif
/* Single owner, SPI mode 0, MSB first, <=400kHz during init. All waits are bounded.
 * select(1) asserts CS. delay_ms must wait at least the requested interval.
 * Call only from boot or the serialized storage task. */
struct cp32_sd_bus {
  uint8_t (*transfer)(uint8_t);
  void (*select)(int);
  void (*delay_ms)(unsigned);
  /* Optional payload burst and sticky transport-error callbacks. */
  int (*receive)(uint8_t *,unsigned);
  int (*error)(void);
  int (*transmit)(const uint8_t *,unsigned);
};
struct cp32_sd {
  const struct cp32_sd_bus *bus;
  uint64_t sectors;
  unsigned ready, block_addressed;
};
#define SD_IO -1
#define SD_TIMEOUT -2
#define SD_UNSUPPORTED -3
#define SD_CRC -4
IRAM_EXT int sd_init(struct cp32_sd *, const struct cp32_sd_bus *);
/* Failure may modify buffer; caller publishes it only on success. */
IRAM_EXT int sd_write(struct cp32_sd *,uint32_t,const unsigned char [512]);
IRAM_EXT int sd_read(struct cp32_sd *,uint32_t lba,unsigned char buffer[512]);
IRAM_EXT int sd_sync(struct cp32_sd *);
#endif
