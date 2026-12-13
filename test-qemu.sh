#!/usr/bin/env bash
# Run the same headless checks locally and on GitHub Actions.
set -euo pipefail
cd "$(dirname "$0")"
jobs=${JOBS:-4}
suite=${1:-all}
case $suite in
    core|arm64|sfos|all) ;;
    *) echo 'Usage: ./test-qemu.sh [core|arm64|sfos|all]' >&2; exit 2 ;;
esac
mkdir -p build
log=build/qemu-"$suite".log
run() {
    echo "== $* ==" | tee -a "$log"
    "$@" 2>&1 | tee -a "$log"
}
check() {
    # Parallel compilation, one QEMU test at a time, including on slower TCG hosts.
    run make -s -j"$jobs" "$@"
}
sfos_seed() {
    if [[ -n ${SFOS_FS:-} ]]; then
        test -r "$SFOS_FS" || { echo "Cannot read $SFOS_FS" >&2; exit 1; }
    elif [[ -f ../sfos/build/sfos.ext4 ]]; then
        SFOS_FS=../sfos/build/sfos.ext4
    else
        local cache=${SF_CACHE:-$HOME/.cache/sf-kernel}
        local archive=sfos-v1.1.0-amd64.ext4.gz
        local hash=77c16363063ae079ba41ae4a74d59d0b9672510ac35e2555a3e66bd85d5e9489
        mkdir -p "$cache"
        SFOS_FS=$cache/$archive
        if [[ ! -f $SFOS_FS ]]; then
            part=$(mktemp "$cache/sfos-XXXXXXXX")
            trap 'rm -f -- "$part"' EXIT
            curl -fsSL --retry 3 --max-time 180 -o "$part" "https://github.com/assnssters/sfos/releases/download/v1.1.0/$archive"
            echo "$hash  $part" | sha256sum -c -
            mv "$part" "$SFOS_FS"
            trap - EXIT
        fi
        echo "$hash  $SFOS_FS" | sha256sum -c -
    fi
    export SFOS_FS
}

: > "$log"
if [[ $suite == core || $suite == all ]]; then
    check all build/shell.img build/sfsh.img
    run ./run.sh test
    for target in test-bash test-shell shell-screenshot test-storage test-formats test-net test-winsock test-policy test-services test-tls test-screen; do
        check "$target"
    done
fi
if [[ $suite == arm64 || $suite == all ]]; then
    check test-arm64
fi
if [[ $suite == sfos || $suite == all ]]; then
    sfos_seed
    check test-screen-sfos
    check test-windows
    if [[ -n ${WINMNG:-} ]]; then check test-winmng; fi
fi
echo "QEMU $suite passed. See $log" | tee -a "$log"
