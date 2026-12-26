#include "dirent.h"

IRAM_EXT int rewinddir(struct dir *dir)
{
  return seekdir(dir,0);
}
