#!/bin/sh
# Start the prebuilt disks from a release or a local build.
set -eu
start=$PWD
cd "$(dirname "$0")"
memory=128M
display='-display none'
runner=tools/run.py
root=
status=
stage=
if [ "${SF_GUI:-0}" = 1 ]; then display=; fi
case "${1:-shell}" in
    shell) image=build/shell.img; set -- -nic none ;;
    gui) image=build/shell.img; display=; set -- -nic none ;;
    sfos|exe)
        case ${SF_NIC:-virtio} in
            virtio) nic=virtio-net-pci,disable-modern=on ;;
            e1000|rtl8139) nic=$SF_NIC ;;
            *) echo 'Expected SF_NIC=virtio, e1000 or rtl8139' >&2; exit 2 ;;
        esac
        image=build/sfos/boot.img
        memory=896M
        root=${SFOS_DIR:-state/sfos}/rootfs.ext4
        seed=${SFOS_FS:-"$PWD/../sfos/build/sfos.ext4"}
        if [ "$1" = exe ] || [ -n "${WIN_APPS:-}${SF_DNS:-}${SF_POLICY:-}" ]; then
            if [ ! -f build/kernel.bin ] || [ ! -f build/sfos/profile ]; then
                echo 'Missing build profile. Run: make build/sfos/boot.img' >&2
                exit 1
            fi
            read -r profile_windows profile_desktop < build/sfos/profile
            export WINDOWS=${WINDOWS:-$profile_windows}
            mkdir -p "$(dirname "$root")"
            stage=$(mktemp -d "$(dirname "$root")/boot-XXXXXXXX")
            trap 'rm -rf -- "$stage"' EXIT
            image=$stage/apps.img
            if [ "$1" = exe ]; then
                shift
                status=--exit-status
                if [ ! -f "$root" ] && [ -z "${SFOS_FS:-}" ] && [ ! -f "$seed" ]; then
                    # A standalone release can start a PE with just a data
                    # volume. Keep it distinct from a future SFOS installation.
                    root=${SFOS_DIR:-state/sfos}/exe.ext4
                    seed=$stage/data
                    mkdir -p "$seed/root"
                    seed=$(cd "$seed" && pwd)
                fi
                set -- --exe "$@"
            else
                seed=${2:-"$seed"}
                if [ "$profile_desktop" != none ]; then export SF_DESKTOP=1; fi
                set -- --cmd '/.sfinit sfos'
            fi
            python3 tools/pack.py build/root "$stage/apps.cpio" --external --win-base "$start" --options sf.quiet=1 "$@"
            python3 tools/disk.py build/boot.bin build/kernel.bin "$stage/apps.cpio" "$image" >&2
        else
            seed=${2:-"$seed"}
        fi
        forward=
        if [ -n "${SF_FORWARD:-}" ]; then
            host_port=${SF_FORWARD%:*}
            guest_port=${SF_FORWARD#*:}
            for port in "$host_port" "$guest_port"; do
                case $port in ''|*[!0-9]*) echo 'Expected SF_FORWARD=host_port:guest_port' >&2; exit 2 ;; esac
                if [ "${#port}" -gt 5 ] || [ "$port" -lt 1 ] || [ "$port" -gt 65535 ]; then
                    echo 'Port must be 1..65535' >&2; exit 2
                fi
            done
            forward=,hostfwd=tcp:127.0.0.1:$host_port-:$guest_port
        fi
        set -- -netdev "user,id=net0$forward" -device "$nic,netdev=net0" \
            -drive "if=none,id=root,format=raw,file=$root" -device virtio-blk-pci,drive=root,disable-modern=on ;;
    *) echo 'Usage: ./run.sh [shell|gui|sfos [sfos.ext4|sfos.ext4.gz]|exe file.exe [args...]]' >&2; exit 2 ;;
esac
if [ ! -r "$image" ]; then
    echo "Missing $image. Run: make $image" >&2
    exit 1
fi
if [ -n "${SF_QMP:-}" ]; then
    set -- "$@" -qmp "unix:$SF_QMP,server=on,wait=off"
fi
if [ -n "$root" ]; then
    if [ ! -f "$root" ]; then
        case "$seed" in /*) ;; *) seed=$start/$seed ;; esac
        tools/mkrootfs.sh "$seed" "$root" >&2
    fi
    if [ -z "$status" ]; then echo "SFOS: $root"; fi
fi
set -- python3 "$runner" $status qemu-system-x86_64 -accel tcg,thread=multi -cpu max -machine pc -m "$memory" -smp 4 \
    -drive "format=raw,file=$image,if=ide,index=0,snapshot=on" -boot c \
    -no-reboot -monitor none "$@" -device isa-debug-exit,iobase=0xf4,iosize=4 \
    -chardev stdio,id=console,signal=off -serial chardev:console $display -vnc 0.0.0.0:4
if [ -z "$stage" ]; then exec "$@"; fi
"$@"
