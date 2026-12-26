/* MINIX utility.c: endian conversion. Explicit bytes preserve the disk ABI
 * without relying on Xtensa alignment or host structure layouts. */
#include "fs.h"

FS_TEXT unsigned fs_u16(const unsigned char *p, unsigned swap)
{
  return swap ? ((unsigned)p[0] << 8) | p[1]
              : ((unsigned)p[1] << 8) | p[0];
}

FS_TEXT unsigned fs_u32(const unsigned char *p, unsigned swap)
{
  return swap ? (fs_u16(p, swap) << 16) | fs_u16(p + 2, swap)
              : (fs_u16(p + 2, swap) << 16) | fs_u16(p, swap);
}
