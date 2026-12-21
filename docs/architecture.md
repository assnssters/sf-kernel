# SF architecture

**English** · [Tiếng Việt](architecture.vi.md)

SF is a freestanding x86-64 kernel (with an AArch64 port) that runs Linux ELF
programs and a subset of Windows PE programs. Around it sit four companion
layers: the SFOS root filesystem, the SF Desktop session, the Windows user-mode
runtime and the sf-display bridge. This document summarizes each layer and how
they meet.

## Boot flow

```
 firmware BIOS (legacy, EDD)
        │  loads the boot sector (MBR) at 0000:7c00
        ▼
 boot sector  ── arch/x86_64/boot.S ── 16-bit real mode
        │  INT 13h (EDD) reads the kernel after the MBR to 0x10000
        │  E820 map, VBE mode 0x142 (1024x768x32), font copy to 0x6100
        ▼
 entry.S  ── 32-bit setup, then long mode, identity map of low 4 GiB
        │  clears BSS, builds the page tables, calls kernel_main
        ▼
 kernel_main (kernel/main.c)
        │  serial, arch, memory, video, policy, net, sysfs
        ▼
 vfs_init (kernel/vfs.c)  +  volume_init (kernel/volume.c)
        │  mounts the root disk (ext4) read-write at /
        │  reads /boot/initramfs.cpio from the ext2 partition; if it starts
        │  with /.sfroot → external_root, archive overlaid on the volume
        ▼
 sfos root volume (ext4 at /)
        │  run_init (kernel/task.c) execs the /.sfroot command line
        │  (default: /.sfinit sfos), or /init for an embedded archive
        ▼
 /.sfinit sfos  (user/init.c)
        │  opens tty1..tty4, one session each
        ▼
 tty1:  /usr/local/bin/sf-login  (XFCE image)
        │  script: exec /usr/local/bin/xstart --login
        ▼
 xstart  (user/sf-desktop/xfce/xstart)
        │  starts D-Bus and Xvfb, then the GTK login (sf-login) or the
        │  session (/opt/xfce/bin/sf-xfce-session): xfwm4, panel, desktop
        ▼
 Xvfb  ── shared XWD file  ($XDG_RUNTIME_DIR/Xvfb_screen0)
        │  mmapped by sf-display
        ▼
 sf-display (xfce/display.c)
        │  SF_DISPLAY_MODE / SF_DISPLAY_FLIP / SF_DISPLAY_INPUT on /dev/tty
        ▼
 framebuffer (arch/x86_64/video.c) ── Bochs VBE ── QEMU window
```

The raw single-disk image uses the same boot sector. `tools/disk.py` writes an
MBR with the boot archive on partition 1 (ext2), a FAT32 partition 2 and the
writable SFOS root on partition 3, and stamps `SFR1` at offset 440. On QEMU the
root can also be a separate `virtio-blk` disk; `block_init` (in
`arch/x86_64/virtio.c`, using `media_root` from `media.c`) prefers the BIOS boot
drive when the MBR carries `SFR1`, then virtio-blk, then ATA PIO.

## 1. sf-kernel

The kernel proper: `arch/x86_64` (boot, entry, CPU, video, disk, network
drivers), `arch/aarch64`, `include/kernel.h` and `kernel/*.c`.

- **Core services**: `memory.c` (paging and the physical allocator),
  `task.c` (tasks, threads, scheduling, `run_init`), `proc.c` (`/proc`),
  `vfs.c` (nodes, mounts, cpio unpack, ext4/fat/ext2 glue), `volume.c`
  (lwext4 on the root device), `section.c` (shared file-backed sections),
  `policy.c` (permission rules), `net.c` with lwIP, `tty.c` (consoles, PTYs,
  keyboard and mouse) and `video.c` (VBE, text console, display ioctls).
- **Linux ABI**: `kernel/linux.c` implements the x86-64 syscall table
  (`syscall` instruction, register order rdi, rsi, rdx, r10, r8, r9) on top of
  the same VFS, memory and task objects.
- **Windows ABI**: `kernel/nt.c` dispatches NT system services
  (`include/nt_services.h`), `kernel/pe.c` is the PE32/PE32+ loader,
  `kernel/winpath.c` maps DOS paths onto the VFS, `kernel/scm.c` is the
  service control manager.
- **Entry points**: `arch/x86_64/cpu.c:trap` routes vector 256 (`syscall`) to
  `linux_call` or `nt_call` by the task's ABI, `int 0x80` from a 32-bit PE to
  `nt_call32`, and other traps to the scheduler or the fault path.
- **Build**: the `Makefile` selects `DESKTOP=none|xfce` and
  `WINDOWS=off|win64|wow64`, and `tools/pack.py` + `tools/disk.py` assemble the
  boot archive and disk image.

Communication inside the kernel is through C function calls and shared
objects (`Object`, `Node`, `Vm`, `Task`, `SharedSection`). Programs see it
through two syscall ABIs and through device files (`/dev/ttyN`, `/dev/fb0`,
`/proc`, `/sys`).

## 2. sfos (userland / operating system)

The SFOS root filesystem lives in the separate `sfos` repository:
`filesystem.sh` unpacks an Ubuntu Base 24.04.4 archive, copies `overlay/` and
builds a 1 GiB ext4 volume labelled `sfos-root` (`make` → `build/sfos.ext4`).

- **Overlay**: `/usr/lib/os-release` (`PRETTY_NAME="SFOS 1.1 (Ubuntu 24.04 LTS)"`),
  `/usr/sbin/sfos-init`, APT sources for `noble`, and single-user APT settings.
- **Role**: it provides the userland (`/bin`, `/usr`, `/etc`, package manager)
  that the kernel runs. `/tmp` is a tmpfs in RAM; the rest is the writable volume.
- **Interface with the kernel**: the kernel mounts the ext4 image as `/`
  (`kernel/volume.c`), and the boot archive adds `/.sfinit`, `/.sfroot`,
  `/Windows/*` and `/.sfbin` on top. `.sfroot` is the NUL-separated
  configuration written by `tools/pack.py` and read by `run_init`
  (`sf.quiet=1`, `sf.exe`, `sf.strace=1` and the command line).

The kernel's copy of the root volume is `state/sfos/rootfs.ext4` (`SFOS_DIR`,
made from `SFOS_FS=../sfos/build/sfos.ext4`): `tools/rootfs.py` writes it on the
first build (a raw ext4 image or `.ext4.gz` is copied, a tar or directory is
unpacked) and later boots reuse it, keeping installed packages and files. Set
`SFOS_DIR` for a new machine.

## 3. sf-desktop

The desktop repository (submodule `user/sf-desktop`, also checkoutable at
`../sf-desktop`) contains the XFCE session:

- **xfce**: `xfce/stage.py` stages XFCE4 (`xfwm4`, panel, Thunar, terminal)
  under `/opt/xfce`, installs `xstart`, `sf-login`, `sf-xfce-session` and
  `sf-display`.

The shared display ABI is `screen.h` (kept identical to
`sf-kernel/include/screen.h`; the build checks with `cmp`).

## 4. Windows runtime

Two halves:

- **Kernel NT subsystem** (`kernel/nt.c`, `kernel/pe.c`, `kernel/winpath.c`,
  `kernel/scm.c`, `kernel/section.c`): PE loading, relocations, imports, PEB,
  TEB and TLS, NT objects and handles, sections and mapped views, the registry,
  DOS path translation and the service manager.
- **User-mode DLLs** (`runtime/*.c`, built with MinGW into
  `/Windows/System32`): `ntdll`, `kernel32`, `user32`, `gdi32`, `msvcrt`,
  `advapi32`, `ws2_32`, `shell32`, `comctl32` and others listed in
  `runtime/modules.txt`; `runtime/i386` adds 32-bit `ntdll`, `kernel32` and
  `msvcrt` for WOW64 console programs. Some sources are compiled from the
  pinned Wine 11.0 tree in `third_party/wine`.

The DLLs enter the kernel through the NT service ABI (`SfModule` 0x2001,
`SfDisplay` 0x1007, `NtCreateFile`, `NtUser*`, ...). DOS drives map onto the VFS
(`kernel/winpath.c`): `C:` is `/Windows`, `Z:` is `/`, so `C:\Apps` is
`/Windows/Apps` and `C:\Windows\System32` is `/Windows/System32`. `C:\Users\root`
and `C:\Windows\Windows\System32` are symlinks to `/root` and
`/Windows/System32`, created by `tools/pack.py`.

## 5. sf-display

The bridge between the X11 desktop and the SF framebuffer:

- **Kernel side** (`arch/x86_64/video.c`, ABI in `include/screen.h`): the
  owning foreground process opens the controlling tty with `SF_DISPLAY_OPEN`,
  sets a VBE mode with `SF_DISPLAY_MODE`, pushes a full XRGB8888 frame with
  `SF_DISPLAY_FLIP`, and polls `SF_DISPLAY_INPUT` for keyboard and mouse
  events. Further ioctls expose Win32 window lists, controls and surfaces
  (`SF_DISPLAY_WIDGETS`, `SF_DISPLAY_CHILDREN`, `SF_DISPLAY_NOTIFY`,
  `SF_DISPLAY_ITEMS`, `SF_DISPLAY_SURFACE`, `SF_DISPLAY_SEND`). `SF_DISPLAY_INFO`
  and `SF_DISPLAY_CAPTURE` query and capture the screen, and `/dev/fb0` offers
  framebuffer reads and `FBIOGET_VSCREENINFO`/`FBIOGET_FSCREENINFO`.
- **User side** (`user/sf-desktop/xfce/display.c`):
  `sf-display` mmaps Xvfb's XWD framebuffer file, validates the header, opens
  `/dev/tty`, sets the mode, then loops: drain SF input and replay it through
  XTest, watch XDamage for repaints, and flip the pixels on damage.

Only one tty can own the display (`display_ioctl` checks the pid in
`arch/x86_64/video.c`). When the owner exits, closes or execs, the kernel
detaches it (`display_detach`, called from `kernel/task.c` and
`kernel/exec.c`) and the tty switches back to the text console, which
`video_switch` sets to 640×480 when no display is active.

## Component map

| Component | Main location | Talks to |
| --- | --- | --- |
| sf-kernel | `arch/`, `kernel/`, `include/` | everything, via syscalls and devices |
| sfos | `../sfos/overlay`, `filesystem.sh` | kernel mounts it as `/` |
| sf-desktop | `user/sf-desktop/` (`xfce`) | display ioctls, X11 socket |
| Windows runtime | `runtime/`, `kernel/nt.c` etc. | NT service ABI, VFS |
| sf-display | `arch/x86_64/video.c`, `xfce/display.c`, `screen.h` | Xvfb XWD file ↔ VBE framebuffer |
