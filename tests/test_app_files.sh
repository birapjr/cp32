#!/bin/sh
set -eu
root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
python3 "$root/tests/kernel/test_app_files.py"
python3 -B "$root/tests/kernel/test_standard_descriptors.py"
