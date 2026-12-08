#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
python3 "$root/tests/kernel/test_app_exec.py"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT HUP INT TERM
cc -std=c99 -Wall -Wextra -Werror -fsanitize=undefined \
  -I"$root/src/apps/lib" "$root/tests/apps/test_execve.c" \
  "$root/src/apps/lib/io.c" "$root/src/apps/hello/hello.c" -o "$work/execve"
for mode in sdk start custom empty wrong; do "$work/execve" "$mode"; done
python3 "$root/tests/kernel/test_setexec.py"
