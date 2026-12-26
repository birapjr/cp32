#include "dirent.h"

IRAM_EXT int rewinddir(struct cp32_dir *dir)
{
  return seekdir(dir,0);
}
