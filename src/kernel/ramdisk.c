#include "ramdisk.h"
#include <string.h>

static unsigned char ramdisk[RAMDISK_SECTORS * RAMDISK_SECTOR_SIZE];
#define RAMDISK_BYTES (RAMDISK_SECTORS * RAMDISK_SECTOR_SIZE)
#define RAMDISK_MAGIC 0x43503332u
#define RAMDISK_VERSION 1u

struct ramdisk_header {
  unsigned magic;
  unsigned version;
  unsigned sector_size;
  unsigned sector_count;
  unsigned checksum;
};

IRAM_EXT static unsigned header_checksum(const struct ramdisk_header *header)
{
  return header->magic ^ header->version ^ header->sector_size ^
         header->sector_count ^ 0xA5A5A5A5u;
}

IRAM_EXT static int valid_sector(unsigned sector)
{
  return sector < RAMDISK_SECTORS;
}

IRAM_EXT int ramdisk_read(unsigned sector, void *buffer)
{
  if (!valid_sector(sector) || buffer == (void *)0) return -1;
  memcpy(buffer, &ramdisk[sector * RAMDISK_SECTOR_SIZE],
         RAMDISK_SECTOR_SIZE);
  return 0;
}

IRAM_EXT int ramdisk_write(unsigned sector, const void *buffer)
{
  if (!valid_sector(sector) || buffer == (const void *)0) return -1;
  memcpy(&ramdisk[sector * RAMDISK_SECTOR_SIZE], buffer,
         RAMDISK_SECTOR_SIZE);
  return 0;
}

void ramdisk_reset(void)
{
  unsigned i;
  for (i = 0; i < RAMDISK_BYTES; ++i) ramdisk[i] = 0;
}

unsigned ramdisk_sector_size(void)
{
  return RAMDISK_SECTOR_SIZE;
}

unsigned ramdisk_sector_count(void)
{
  return RAMDISK_SECTORS;
}

unsigned ramdisk_capacity(void)
{
  return RAMDISK_SECTORS * RAMDISK_SECTOR_SIZE;
}

IRAM_EXT static int valid_range(unsigned offset, unsigned length)
{
  return offset <= RAMDISK_BYTES && length <= RAMDISK_BYTES - offset;
}

IRAM_EXT int ramdisk_read_bytes(unsigned offset, void *buffer, unsigned length)
{
  if (!valid_range(offset, length) || (length != 0 && buffer == (void *)0))
    return -1;
  if (length != 0) memcpy(buffer, &ramdisk[offset], length);
  return 0;
}

IRAM_EXT int ramdisk_write_bytes(unsigned offset, const void *buffer, unsigned length)
{
  if (!valid_range(offset, length) || (length != 0 && buffer == (const void *)0))
    return -1;
  if (length != 0) memcpy(&ramdisk[offset], buffer, length);
  return 0;
}

IRAM_EXT int ramdisk_checksum(unsigned offset, unsigned length, unsigned *checksum)
{
  unsigned i;
  unsigned value = 2166136261u;
  if (!valid_range(offset, length) || checksum == (unsigned *)0) return -1;
  for (i = 0; i < length; ++i) {
    value ^= ramdisk[offset + i];
    value *= 16777619u;
  }
  *checksum = value;
  return 0;
}

int ramdisk_format(void)
{
  struct ramdisk_header header;
  ramdisk_reset();
  header.magic = RAMDISK_MAGIC;
  header.version = RAMDISK_VERSION;
  header.sector_size = RAMDISK_SECTOR_SIZE;
  header.sector_count = RAMDISK_SECTORS;
  header.checksum = header_checksum(&header);
  return ramdisk_write_bytes(0, &header, sizeof(header));
}

int ramdisk_is_formatted(void)
{
  struct ramdisk_header header;
  if (ramdisk_read_bytes(0, &header, sizeof(header)) != 0) return 0;
  return header.magic == RAMDISK_MAGIC &&
         header.version == RAMDISK_VERSION &&
         header.sector_size == RAMDISK_SECTOR_SIZE &&
         header.sector_count == RAMDISK_SECTORS &&
         header.checksum == header_checksum(&header);
}
