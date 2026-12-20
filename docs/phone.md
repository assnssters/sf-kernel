# SF on a Phone

**English** · [Tiếng Việt](phone.vi.md)

Neither repository targets a phone today. SF Kernel is a freestanding PC
kernel (x86-64 with a QEMU `virt` AArch64 port) and SFOS is an amd64 Ubuntu
Base root filesystem. This page surveys the five parts a phone OS needs
against what the tree actually contains. Every claim below points at code or
existing documentation; nothing is planned hardware support.

## Summary

| Component | Today | Status |
| --- | --- | --- |
| Kernel | `sf-kernel`, own ELF loader and syscalls, AArch64 at EL1 | Present, phone drivers absent |
| Userland | `sfos`, Ubuntu Base 24.04 amd64 rootfs | Present on amd64, no arm64 rootfs |
| Desktop / phone UI | XFCE, KDE Plasma 6.6.7, native X11/Wayland subset | Desktop only, no touch UI |
| App runtime | Linux ELF, Win32/PE subset, Bash/BusyBox | Partial, no Android/APK |
| Display / touch | VBE framebuffer, PS/2 keyboard and mouse | Mouse-only, touch absent |

## Boot flow

What runs today on QEMU (no bootloader stage, no device tree):

```
QEMU -kernel / -drive
        |
        v
+-----------------------------+
| arch/aarch64/entry.S        |  EL1, stack, vectors, VBAR_EL1
|   bl kernel_main            |
+--------------+--------------+
               v
+-----------------------------+
| kernel/main.c kernel_main   |
|  serial_init, arch_init,    |
|  memory_init, vfs_init,     |
|  policy_init, net_init,     |
|  sysfs_init, run_init       |
+--------------+--------------+
               v
+-----------------------------+
| kernel/task.c run_init      |
|  opens /dev/console         |
|  execs /init                |
+--------------+--------------+
               v
+-----------------------------+      +--------------------------+
| /init                       |      | ARM64 default app:       |
| x86-64: user/init.c sfinit  |      | user/sfsh.c static shell |
| forks 4 tty sessions        |      | (make arm64 ARM_APP=...) |
+--------------+--------------+      +--------------------------+
               v
+-----------------------------+
| bash on /dev/tty1..4        |
| `xstart` starts the desktop |
+-----------------------------+
```

On a real phone the same chain would look like this. The stages marked
**missing** have no code in either repository:

```
U-Boot / ABL          <- missing (QEMU loads the ELF directly)
   |  loads kernel + DTB
   v
Linux-family kernel   <- SF Kernel exists for QEMU virt only
   |  ARM64, EL1        no DTB parsing, no SoC drivers
   v
init                  <- exists on amd64 images (/.sfinit)
   |                     ARM64 boots a shell instead
   v
services              <- missing (no telephony, no service manager on ARM)
   |  modem, audio, power
   v
UI                    <- desktop sessions only, no touch UI
```

## 1. Kernel

**Purpose.** SF Kernel is the whole system core: it provides the ELF
loader, the Linux syscall dispatcher, processes and threads, virtual
memory, the VFS, networking and the terminal layer.

**Main files.**

- Core: `kernel/main.c`, `kernel/task.c`, `kernel/memory.c`, `kernel/vfs.c`,
  `kernel/exec.c`, `kernel/linux.c`, `kernel/net.c`, `kernel/tty.c`,
  `kernel/proc.c`, `kernel/poll.c`, `kernel/sysfs.c`, `kernel/volume.c`.
- x86-64 board: `arch/x86_64/boot.S`, `entry.S`, `cpu.c`, `video.c`,
  `media.c`, `ide.c`, `virtio.c`, `e1000.c`, `rtl8139.c`.
- AArch64 board: `arch/aarch64/entry.S`, `cpu.c`, `linux.c`, `virtio.c`,
  `io.h`, `mmu.h`, `link.ld`, `Makefile`.
- Headers: `include/kernel.h`, `include/screen.h`, `include/arch/cc.h`.

**ARM64 support.** Yes, in `arch/aarch64/` (documented in
[arm64.md](arm64.md)). The port boots at EL1, runs AArch64 ELF programs at
EL0, and targets the fixed QEMU `virt` layout: one CPU, 256 MiB RAM, GICv2,
the architectural timer, PL011 serial, PL031 RTC, and legacy VirtIO MMIO
block and network devices. `include/kernel.h` sets `ARCH_NAME` to
`aarch64`, `ELF_MACHINE` 183 and `SYSCALL_SIZE` 4, and
`arch/aarch64/linux.c` translates Linux asm-generic syscall numbers to SF's
common dispatcher. `arch/aarch64/Makefile` leaves out `kernel/nt.c`,
`kernel/pe.c`, `kernel/scm.c`, `kernel/ext2.c` and `kernel/fat32.c`, so the
ARM build has no Windows PE support, no Windows service manager and no
FAT/ext2 filesystem drivers. Many files guard PC-only code with
`#ifdef __aarch64__` / `#ifndef __aarch64__` (`kernel/memory.c`,
`kernel/vfs.c`, `kernel/tty.c`, `kernel/sysfs.c`, `kernel/exec.c`,
`kernel/task.c`, `kernel/net.c`, `kernel/poll.c`, `kernel/lib.c`).
`kernel/main.c` skips `video_init()` on ARM64.

**Gaps for a phone.**

- No device tree parsing and no U-Boot/ABL handoff: the board is hardcoded
  to QEMU `virt` in `arch/aarch64/cpu.c` and `mmu.h`.
- No drivers for phone SoCs (Qualcomm, MediaTek, Samsung and similar): no
  display controller, no touch controller, no modem, no camera, no audio,
  no Wi-Fi/Bluetooth, no SDIO, no charger or battery fuel gauge, no thermal
  or CPU frequency control. A grep for `wifi`, `bluetooth`, `modem`,
  `battery` and `touch` in `arch/` and `kernel/` finds nothing.
- No suspend/resume path. `arch_pause()` is `yield` on ARM and the idle
  loop waits for interrupts; there is no power management.
- One CPU per QEMU target, 64 task slots, a 512 KiB user stack and 191-byte
  paths (`include/kernel.h`). Physical ARM boards are explicitly
  unsupported in [arm64.md](arm64.md).
- The ARM build has no graphical console (serial only), no PE loader and no
  service manager.

## 2. Userland / OS

**Purpose.** `sfos` builds the root filesystem that the kernel boots into.

**Main files.** `sfos/filesystem.sh`, `sfos/Makefile`, and the overlay:
`overlay/etc/apt/sources.list.d/ubuntu.sources`,
`overlay/etc/apt/apt.conf.d/99sfos`, `overlay/etc/hosts`,
`overlay/usr/lib/os-release`, `overlay/usr/sbin/sfos-init`.

**What exists.** The seed is Ubuntu Base 24.04.4 LTS for amd64, verified by
SHA-256, unpacked with owners preserved, overlaid, and written into a 1 GiB
ext4 image (label `sfos-root`, 4 KiB blocks) with `mke2fs -d` and checked by
`e2fsck -fn`. The init inside the full image is `/.sfinit`, built from
`user/init.c`: it opens `/dev/console`, forks four tty sessions, and
optionally runs `sf-login` on tty1. The `sfos-init` script in the overlay is
minimal; it prints a banner and `exec /bin/sh -i`.

**Gaps for a phone.**

- No arm64 rootfs in this repository. The ARM64 target uses a packed
  `app.cpio` with glibc libraries, or an Alpine rootfs passed as `ROOTFS`
  ([arm64.md](arm64.md)).
- No telephony stack (oFono, ModemManager), no NetworkManager, no Bluetooth
  or audio stack, no power daemon.
- No systemd session: the README says packages that need a full systemd
  session are outside the verified configuration.
- Single user (`root`), no user accounts beyond the optional `sf-login`,
  no OTA/update mechanism, no recovery or fastboot partition layout.
- No Android container (Waydroid) and no APK support.

## 3. Desktop / phone UI

**Purpose.** The graphical shell and session that runs on the terminal.

**Main files.** `user/sf-desktop/` (a submodule): `native/`
(`desktop.c`, `display.c`, `panel.c`, `frame.c`, `terminal.c`, `x11.c`,
`wayland.c`, `files.c`, `clock.c`, `memory.c`), `plasma/` (`xstart`,
`display.c`, `windows.cpp`, `stage.py`), `xfce/` (`xstart`, `display.c`,
`session`, `stage.py`). User documentation is in
[desktop.md](desktop.md).

**What exists.** Three desktop choices selected at build time:
`DESKTOP=xfce` (default), `DESKTOP=native` and `DESKTOP=plasma` (KDE Plasma
6.6.7 over Xvfb, D-Bus and KWin X11). The native session implements a
subset of X11 and Wayland. All three are desktop layouts designed for
800×600 up to 1920×1080, driven by a keyboard and a mouse.

**Gaps for a phone.**

- No phone UI: no status bar with signal, battery or clock, no dialer, SMS,
  contacts, camera or settings app for radios, no notification shade.
- No touch input and no gesture navigation. `native/wayland.c` registers
  `get_touch` as `unsupported`, and the seat exposes only pointer and
  keyboard.
- No on-screen keyboard, no portrait layout, no rotation, no DPI or safe-area
  handling for a small panel.

## 4. Application runtime

**Purpose.** Which programs the system can run.

**Main files.** `kernel/exec.c`, `kernel/pe.c`, `kernel/nt.c`,
`runtime/` (`modules.txt`, `user32.c`, `kernel32.c`, `ntdll.S`,
`controls.c`, `i386/`), `third_party/wine/`.

**What exists.**

- Linux ELF programs on both architectures: static binaries, PIE and
  `PT_INTERP` (`kernel/exec.c`).
- A subset of Windows PE32/PE32+ programs on x86-64 only, with Win32/NT
  DLLs whose implementations compile selected Wine 11.0 sources
  (`kernel/pe.c`, `kernel/nt.c`, `runtime/modules.txt`). WOW64 adds i386
  `ntdll`, `kernel32` and `msvcrt` for console programs only.
- Bash and BusyBox as the base shell environment.

**Gaps for a phone.**

- No Android runtime: no dalvik/ART, no APK installer, no Bionic, no Java
  framework. Nothing in the tree provides it.
- No Windows runtime on ARM64 (PE and NT files are excluded from the ARM
  build), and no arm64 Wine.
- Compatibility is partial: the README lists the limits for Linux and
  Windows API coverage.

## 5. Display and touch

**Purpose.** Getting pixels out and input in.

**Main files.** `include/screen.h`, `arch/x86_64/video.c`, `kernel/tty.c`,
`user/sf-desktop/native/display.c`, `user/sf-desktop/plasma/display.c`.

**What exists.**

- Display: a Bochs/QEMU VBE framebuffer, 32-bit XRGB. The default mode is
  1024×768 (`SF_WIDTH`, `SF_HEIGHT`); a graphical session can request
  800×600 up to 1920×1080 with widths divisible by eight
  (`SF_MAX_WIDTH`, `SF_MAX_HEIGHT`). The text console is 80×30
  (`COLS`×`ROWS`). User space talks to the kernel through the display
  ioctls in `screen.h` (`SF_DISPLAY_OPEN`, `_FLIP`, `_INPUT`, `_LIST`,
  `_SEND`, `_CLOSE`, `_INFO`, `_CAPTURE`, `_SURFACE`, `_MODE`, `_WIDGETS`,
  `_CHILDREN`, `_NOTIFY`, `_ITEMS`), plus `SF_WM_LIST`.
- Input: `SfInput` events of type `SF_KEY`, `SF_MOUSE`, `SF_REPAINT` and
  `SF_WINDOWS`, queued 128 deep per display. On x86-64, `kernel/tty.c`
  reads the i8042 controller: scancodes are translated to ASCII, and the
  auxiliary port delivers standard three-byte PS/2 **relative** mouse
  packets (`SF_MOUSE` with dx/dy). On ARM64, `tty_poll()` reads the PL011
  serial port only.

**Gaps for a phone.**

- No touchscreen. There is no evdev or `/dev/input` layer, no
  `input_event`, no multitouch (`ABS_MT_*`) protocol, no `BTN_TOUCH`, and no
  absolute pointer. The Wayland seat's `get_touch` is `unsupported`.
- No on-screen keyboard, no rotation or orientation handling, no panel
  backlight or brightness control, no GPU acceleration (software rendering
  only, per [desktop.md](desktop.md)).
- No framebuffer or graphical console on ARM64 (serial only), and no ARM
  display driver.
- No audio output device and no haptics.

## What is actually missing for a phone

In short: the ARM64 kernel and amd64 userland exist, but almost every
phone-specific piece is absent. Missing are the bootloader and device tree
handoff, SoC drivers (display, touch, modem, audio, Wi-Fi, camera, power),
telephony services, an arm64 phone rootfs, a touch-first UI, and an Android
app runtime. Adding them would be new work; nothing here is a hidden phone
mode.
