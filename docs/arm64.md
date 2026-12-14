# ARM64 on QEMU virt

The AArch64 port boots SF at EL1 and runs Linux AArch64 ELF programs at EL0. It shares the ELF loader, task scheduler, memory allocator, VFS, process policy, lwIP and lwext4 with the PC kernel. The board configuration uses one CPU, 256 MiB of RAM, GICv2, the architectural timer, a PL011 serial console, PL031 RTC and legacy VirtIO MMIO block and network devices.

On Debian or Ubuntu, install `gcc-aarch64-linux-gnu libc6-dev-arm64-cross binutils-aarch64-linux-gnu qemu-system-arm e2fsprogs make python3`. Run the following commands from the checkout.

```sh
make -j8 test-arm64
make arm64
aarch64-linux-gnu-gcc -Os examples/hello.c -o build/hello-arm
make arm64 ARM_APP=build/hello-arm CMD='one "two words"'
```

`make arm64-image` builds `build/aarch64/app.elf` with the executable at `/init`. `ARM_LIB` selects the directory for the glibc loader, libc and libm. For a larger system, use an ARM64 root filesystem with `arm64-boot`. Each run imports a copy into `build/aarch64/rootfs.ext4`. `CMD` then names the guest command including its arguments.

```sh
curl -fLO https://dl-cdn.alpinelinux.org/alpine/v3.21/releases/aarch64/alpine-minirootfs-3.21.3-aarch64.tar.gz
echo 'ead8a4b37867bd19e7417dd078748e2312c0aea364403d96758d63ea8ff261ea  alpine-minirootfs-3.21.3-aarch64.tar.gz' | sha256sum -c -
make -j8 arm64-boot ROOTFS=alpine-minirootfs-3.21.3-aarch64.tar.gz CMD="/bin/sh -c 'uname -m && cat /etc/alpine-release && apk --version'"
```

`make test-arm64` checks static and dynamic glibc, signal return, page protection, fork, thread-local storage, pthread join, pseudo-terminals, DHCP, loopback UDP and a persisted ext4 write. The [PTY test](../tests/pty.h) opens two pairs through `/dev/ptmx` and exercises raw and canonical input, foreground signals and hangup. The read-only fault in `build/aarch64/check.log` comes from a child whose parent verifies `SIGSEGV`. The test then checks the disk with `e2fsck` and reads back the file with `debugfs`.

This target currently uses the fixed QEMU virt board layout. Windows PE32 and PE32+ programs and the graphical console are available on the x86-64 target. ARM32, Windows on ARM and physical ARM boards remain unsupported.
