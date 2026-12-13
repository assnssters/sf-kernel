#!/bin/sh
# Start the prebuilt disks from a release or a local build.
set -eu
cd "$(dirname "$0")"
case "${1:-shell}" in
    shell) image=build/shell.img; runner=tools/run.py ;;
    test)  image=build/sf.img; runner=tools/test.py ;;
    *) echo 'Usage: ./run.sh [shell|test]' >&2; exit 2 ;;
esac
if [ ! -r "$image" ]; then
    echo "Missing $image. Run: make $image" >&2
    exit 1
fi
exec python3 "$runner" qemu-system-x86_64 -accel tcg -cpu max -machine pc -m 128M -smp 1 \
    -drive "format=raw,file=$image,if=ide,index=0,snapshot=on" -boot c \
    -no-reboot -monitor none -nic none -device isa-debug-exit,iobase=0xf4,iosize=4 \
    -chardev stdio,id=console,signal=off -serial chardev:console -display none
