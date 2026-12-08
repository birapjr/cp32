#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT HUP INT TERM
python3 -B - "$root" "$work/disk" <<'PY'
from pathlib import Path
import sys
sys.path.insert(0,sys.argv[1]+'/tools')
from make_minix_demo import build_image
Path(sys.argv[2]).write_bytes(build_image(True))
PY
cc -std=c99 -Wall -Wextra -Werror -fsanitize=undefined -I"$root/src/fs" -I"$root/src/apps/hello" \
 "$root/tests/fs/test_fproc.c" "$root"/src/fs/*.c -o "$work/test"
"$work/test" "$work/disk"
# hello --access uses the actual app library, FS records and permission walker.
cc -std=c99 -Wall -Wextra -Werror -fsanitize=undefined -I"$root/src/fs" -I"$root/src/apps/hello" -I"$root/src/apps/lib" \
 "$root/tests/apps/test_access.c" "$root/src/apps/hello/hello.c" "$root/src/apps/lib/io.c" "$root"/src/fs/*.c -o "$work/access"
python3 -B - "$root" "$work/access.img" <<'PY'
from pathlib import Path
import sys
sys.path.insert(0,sys.argv[1]+'/tools')
from make_minix_demo import build_image
Path(sys.argv[2]).write_bytes(build_image(True,hello=b'permission fixture'))
PY
for option in --access --perm --ns; do
 "$work/access" "$work/access.img" ram "$option"
 if [ -f "$root/src/build-ram/minix-demo.img" ]; then "$work/access" "$root/src/build-ram/minix-demo.img" ram "$option"; fi
 if [ -f "$root/src/build/sdcard.img" ]; then "$work/access" "$root/src/build/sdcard.img" sd "$option"; fi
done
for ram in 0 1; do
 set --
 for source in "$root"/src/fs/*.c; do
  if [ "$ram" = 1 ] && [ "${source##*/}" = create.c ]; then continue; fi
  set -- "$@" "$source"
 done
 cc -std=c99 -Wall -Wextra -Werror -fsanitize=undefined -DCP32_ROOT_RAM="$ram" \
  -I"$root/src/fs" -I"$root/src/apps/hello" "$root/tests/fs/test_permissions.c" "$@" -o "$work/permissions"
 "$work/permissions" "$work/disk"
 cc -std=c99 -Wall -Wextra -Werror -fsanitize=undefined -DCP32_ROOT_RAM="$ram" \
  -I"$root/src/fs" -I"$root/src/apps/hello" "$root/tests/fs/test_namespace.c" "$@" -o "$work/namespace"
 "$work/namespace" "$work/disk"
done
