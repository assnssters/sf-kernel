#!/bin/sh
set -eu
export PATH="$PATH:/usr/sbin:/sbin"
exec python3 "$(dirname "$0")/rootfs.py" "$@"
