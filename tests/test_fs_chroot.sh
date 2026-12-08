#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT HUP INT TERM
python3 -B - "$root" "$work/volume" <<'PY'
from pathlib import Path
import sys
sys.path.insert(0,sys.argv[1]+'/tools')
from make_minix_demo import build_image
Path(sys.argv[2]).write_bytes(build_image(True))
PY
for ram in 0 1; do
 set --
 for source in "$root"/src/fs/*.c; do
  if [ "$ram" = 1 ] && [ "${source##*/}" = create.c ]; then continue; fi
  set -- "$@" "$source"
 done
 cc -std=c99 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover=all -DCP32_ROOT_RAM="$ram" \
  -I"$root/src/fs" -I"$root/src/apps/lib" "$root/tests/fs/test_chroot.c" "$root/src/apps/hello/hello.c" \
  "$root/src/apps/lib/io.c" "$@" -o "$work/test"
 "$work/test" "$work/volume"
done
