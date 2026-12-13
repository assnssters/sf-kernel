#!/bin/sh
# Start the prebuilt disks from a release or a local build.
set -eu
start=$PWD
cd "$(dirname "$0")"
memory=128M
runner=tools/run.py
root=
case "${1:-shell}" in
    shell) image=build/shell.img; set -- -nic none ;;
    test)  image=build/sf.img; runner=tools/test.py; set -- -nic none ;;
    sfos)
        image=build/sfos/boot.img
        memory=896M
        root=${SFOS_DIR:-state/sfos}/rootfs.ext4
        seed=${2:-"$PWD/../sfos/build/sfos.ext4"}
        set -- -netdev user,id=net0 -device virtio-net-pci,netdev=net0,disable-modern=on \
            -drive "if=none,id=root,format=raw,file=$root" -device virtio-blk-pci,drive=root,disable-modern=on ;;
    *) echo 'Usage: ./run.sh [shell|test|sfos [sfos.ext4|sfos.ext4.gz]]' >&2; exit 2 ;;
esac
if [ ! -r "$image" ]; then
    echo "Missing $image. Run: make $image" >&2
    exit 1
fi
if [ -n "$root" ]; then
    if [ ! -f "$root" ]; then
        case "$seed" in /*) ;; *) seed=$start/$seed ;; esac
        tools/mkrootfs.sh "$seed" "$root"
    fi
    echo "SFOS: $root"
fi
exec python3 "$runner" qemu-system-x86_64 -accel tcg -cpu max -machine pc -m "$memory" -smp 1 \
    -drive "format=raw,file=$image,if=ide,index=0,snapshot=on" -boot c \
    -no-reboot -monitor none "$@" -device isa-debug-exit,iobase=0xf4,iosize=4 \
    -chardev stdio,id=console,signal=off -serial chardev:console -display none
