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
volume=build_image()
Path(sys.argv[2]+'/little').write_bytes(volume)
Path(sys.argv[2]+'/big').write_bytes(swapped(volume))
PY
cc -std=c99 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover=all \
 -I"$root/src/fs" "$root/tests/fs/test_getcwd.c" "$root"/src/fs/*.c -o "$work/test"
"$work/test" "$work/little"
"$work/test" "$work/big"
