#include "ramdisk.h"
#include <string.h>

static unsigned char ramdisk[CP32_RAMDISK_SECTORS * CP32_RAMDISK_SECTOR_SIZE];
#define RAMDISK_BYTES (CP32_RAMDISK_SECTORS * CP32_RAMDISK_SECTOR_SIZE)
#define RAMDISK_MAGIC 0x43503332u
#define RAMDISK_VERSION 1u

struct ramdisk_header {
  unsigned magic;
  unsigned version;
  unsigned sector_size;
  unsigned sector_count;
  unsigned checksum;
};

CP32_IRAM_EXT static unsigned header_checksum(const struct ramdisk_header *header)
{
  return header->magic ^ header->version ^ header->sector_size ^
         header->sector_count ^ 0xA5A5A5A5u;
}

CP32_IRAM_EXT static int valid_sector(unsigned sector)
{
  return sector < CP32_RAMDISK_SECTORS;
}

CP32_IRAM_EXT int cp32_ramdisk_read(unsigned sector, void *buffer)
{
  if (!valid_sector(sector) || buffer == (void *)0) return -1;
  memcpy(buffer, &ramdisk[sector * CP32_RAMDISK_SECTOR_SIZE],
         CP32_RAMDISK_SECTOR_SIZE);
  return 0;
}

CP32_IRAM_EXT int cp32_ramdisk_write(unsigned sector, const void *buffer)
{
  if (!valid_sector(sector) || buffer == (const void *)0) return -1;
  memcpy(&ramdisk[sector * CP32_RAMDISK_SECTOR_SIZE], buffer,
         CP32_RAMDISK_SECTOR_SIZE);
  return 0;
}

void cp32_ramdisk_reset(void)
{
  unsigned i;
  for (i = 0; i < RAMDISK_BYTES; ++i) ramdisk[i] = 0;
}

unsigned cp32_ramdisk_sector_size(void)
{
  return CP32_RAMDISK_SECTOR_SIZE;
}

unsigned cp32_ramdisk_sector_count(void)
{
  return CP32_RAMDISK_SECTORS;
}

unsigned cp32_ramdisk_capacity(void)
{
  return CP32_RAMDISK_SECTORS * CP32_RAMDISK_SECTOR_SIZE;
}

CP32_IRAM_EXT static int valid_range(unsigned offset, unsigned length)
{
  return offset <= RAMDISK_BYTES && length <= RAMDISK_BYTES - offset;
}

CP32_IRAM_EXT int cp32_ramdisk_read_bytes(unsigned offset, void *buffer, unsigned length)
{
  if (!valid_range(offset, length) || (length != 0 && buffer == (void *)0))
    return -1;
  if (length != 0) memcpy(buffer, &ramdisk[offset], length);
  return 0;
}

CP32_IRAM_EXT int cp32_ramdisk_write_bytes(unsigned offset, const void *buffer, unsigned length)
{
  if (!valid_range(offset, length) || (length != 0 && buffer == (const void *)0))
    return -1;
  if (length != 0) memcpy(&ramdisk[offset], buffer, length);
  return 0;
}

CP32_IRAM_EXT int cp32_ramdisk_checksum(unsigned offset, unsigned length, unsigned *checksum)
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

/* LZ4 block lengths use a nibble followed by 255-byte extensions. Bound
 * each addition against the remaining volume before advancing either span. */
CP32_IRAM_EXT static int block_length(const unsigned char *block, unsigned size,
    unsigned *input, unsigned nibble, unsigned limit, unsigned *length)
{
  unsigned extra;
  *length = nibble;
  if (nibble > limit) return -1;
  if (nibble == 15) {
    do {
      if (*input == size) return -1;
      extra = block[(*input)++];
      if (extra > limit - *length) return -1;
      *length += extra;
    } while (extra == 255);
  }
  return 0;
}

/* CP32 packages the MINIX RAM root as one LZ4 block. Decode directly into
 * its reserved 64 KiB array. Every match reads only bytes restored during
 * this invocation, including overlapping copies such as a run of zeros. */
CP32_IRAM_EXT int cp32_ramdisk_restore_lz4(const unsigned char *block,
    unsigned size, unsigned expected)
{
  unsigned input = 0, output = 0;
  unsigned token, length, distance, checksum;
  while (block && input < size) {
    token = block[input++];
    if (block_length(block, size, &input, token >> 4, RAMDISK_BYTES - output,
                     &length) || length > size - input) break;
    memcpy(ramdisk + output, block + input, length);
    output += length;
    input += length;
    if (input == size) {
      /* A full LZ4 block ends with at least five literal bytes. */
      if (length >= 5 && output == RAMDISK_BYTES &&
          !cp32_ramdisk_checksum(0, output, &checksum) && checksum == expected)
        return 0;
      break;
    }
    /* The last match must start at least 12 bytes before the end. */
    if (size - input < 2 || RAMDISK_BYTES - output < 12) break;
    distance = block[input] | ((unsigned)block[input + 1] << 8);
    input += 2;
    if (!distance || distance > output ||
        block_length(block, size, &input, token & 15, RAMDISK_BYTES - output - 4,
                     &length)) break;
    length += 4;
    while (length--) {
      ramdisk[output] = ramdisk[output - distance];
      output++;
    }
  }
  /* A failed restore cannot leave a partly initialized filesystem mounted. */
  cp32_ramdisk_reset();
  return -1;
}

int cp32_ramdisk_format(void)
{
  struct ramdisk_header header;
  cp32_ramdisk_reset();
  header.magic = RAMDISK_MAGIC;
  header.version = RAMDISK_VERSION;
  header.sector_size = CP32_RAMDISK_SECTOR_SIZE;
  header.sector_count = CP32_RAMDISK_SECTORS;
  header.checksum = header_checksum(&header);
  return cp32_ramdisk_write_bytes(0, &header, sizeof(header));
}

int cp32_ramdisk_is_formatted(void)
{
  struct ramdisk_header header;
  if (cp32_ramdisk_read_bytes(0, &header, sizeof(header)) != 0) return 0;
  return header.magic == RAMDISK_MAGIC &&
         header.version == RAMDISK_VERSION &&
         header.sector_size == CP32_RAMDISK_SECTOR_SIZE &&
         header.sector_count == CP32_RAMDISK_SECTORS &&
         header.checksum == header_checksum(&header);
}
