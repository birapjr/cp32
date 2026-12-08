#!/bin/sh
set -eu
exec python3 -B "$(dirname "$0")/kernel/test_reboot.py"
