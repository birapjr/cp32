#include <string.h>
#include "../src/kernel/ramdisk.h"

int main(void)
{
  unsigned char in[RAMDISK_SECTOR_SIZE];
  unsigned char out[RAMDISK_SECTOR_SIZE];
  unsigned i;
  unsigned checksum_a;
  unsigned checksum_b;
  if (ramdisk_sector_size() != RAMDISK_SECTOR_SIZE) return 1;
  if (ramdisk_sector_count() != RAMDISK_SECTORS) return 1;
  if (ramdisk_capacity() !=
      RAMDISK_SECTOR_SIZE * RAMDISK_SECTORS) return 1;
  if (ramdisk_write_bytes(3, in, 7) != 0) return 1;
  if (ramdisk_read_bytes(3, out, 7) != 0 || memcmp(in, out, 7) != 0) return 1;
  if (ramdisk_read_bytes(ramdisk_capacity() - 1, out, 2) == 0) return 1;
  if (ramdisk_checksum(3, 7, &checksum_a) != 0) return 1;
  if (ramdisk_checksum(3, 7, &checksum_b) != 0 || checksum_a != checksum_b) return 1;
  if (ramdisk_checksum(3, 7, (unsigned *)0) == 0) return 1;
  if (ramdisk_is_formatted()) return 1;
  if (ramdisk_format() != 0 || !ramdisk_is_formatted()) return 1;
  for (i = 0; i < sizeof(in); ++i) in[i] = (unsigned char)i;
  ramdisk_reset();
  if (ramdisk_read(0, out) != 0) return 1;
  for (i = 0; i < sizeof(out); ++i) if (out[i] != 0) return 1;
  if (ramdisk_write(0, in) != 0) return 1;
  if (ramdisk_read(0, out) != 0 || memcmp(in, out, sizeof(in)) != 0) return 1;
  if (ramdisk_read(RAMDISK_SECTORS, out) == 0) return 1;
  if (ramdisk_write(0, (const void *)0) == 0) return 1;
  return 0;
}
