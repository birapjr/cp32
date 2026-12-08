#include "ramdisk.h"
#include "minix-demo.h"

/* Restore the entire writable boot volume before tasks start. */
CP32_IRAM_EXT int cp32_minix_demo_init(void)
{
  return cp32_ramdisk_restore_lz4(cp32_demo_lz4, sizeof(cp32_demo_lz4),
                                 CP32_DEMO_CHECKSUM);
}
