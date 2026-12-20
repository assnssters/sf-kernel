#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"

JOBS="${JOBS:-4}"
WINDOWS="${WINDOWS:-off}"
SFOS_FS="${SFOS_FS:-../sfos/build/sfos.ext4}"

exec make -j"$JOBS" xfce-image \
  DESKTOP=xfce \
  WINDOWS="$WINDOWS" \
  SFOS_FS="$SFOS_FS"
