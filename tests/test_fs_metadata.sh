#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT HUP INT TERM
python3 -B - "$root" "$work" <<'PY'
from pathlib import Path
import sys
sys.path[:0]=[sys.argv[1]+'/tools',sys.argv[1]+'/tests/fs']
from make_minix_demo import build_image
from test_fsck import swapped
disk=build_image()
Path(sys.argv[2]+'/native').write_bytes(disk)
Path(sys.argv[2]+'/swapped').write_bytes(swapped(disk))
PY
for ram in 0 1; do
 set --
 for source in "$root"/src/fs/*.c; do
  if [ "$ram" = 1 ] && [ "${source##*/}" = create.c ]; then continue; fi
  set -- "$@" "$source"
 done
 cc -std=c99 -Wall -Wextra -Werror -fsanitize=undefined -DCP32_ROOT_RAM="$ram" -I"$root/src/fs" -I"$root/src/apps/lib" \
  "$root/tests/fs/test_metadata.c" "$root/src/apps/hello/hello.c" "$root/src/apps/lib/io.c" "$@" -o "$work/meta"
 for disk in native swapped; do
  if [ "$ram" = 1 ]; then "$work/meta" "$work/$disk" ram; else
   for mode in sd ram collision checks; do "$work/meta" "$work/$disk" "$mode"; done
  fi
 done
done
