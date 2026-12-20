#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"

WINDOWS="${WINDOWS:-off}"
SFOS_FS="${SFOS_FS:-../sfos/build/sfos.ext4}"

case "${1:-gui}" in
  gui)
    exec make xfce-gui DESKTOP=xfce WINDOWS="$WINDOWS" SFOS_FS="$SFOS_FS"
    ;;
  console)
    exec make xfce-console DESKTOP=xfce WINDOWS="$WINDOWS" SFOS_FS="$SFOS_FS"
    ;;
  *)
    echo "Usage: $0 [gui|console]" >&2
    exit 2
    ;;
esac
