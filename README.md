# SF Kernel

**English** · [Tiếng Việt](README.vi.md) · [SFOS](https://github.com/assnssters/sfos) · [SF Desktop](https://github.com/assnssters/sf-desktop)

SF is a freestanding kernel that runs Linux ELF programs and a subset of Windows PE programs on x86-64. Start with Bash and BusyBox, boot a writable Ubuntu-based SFOS volume, or build a single raw disk with an XFCE or KDE Plasma desktop. The [ARM64 port](docs/arm64.md) runs Linux programs on QEMU `virt`.

## Build and boot

On an x86-64 Debian or Ubuntu host, install the tools for the default build. Use Ubuntu 26.04 for the XFCE and Plasma desktop packages.

```sh
sudo apt-get update
sudo apt-get install git build-essential python3 musl-tools busybox-static file \
    e2fsprogs dosfstools fakeroot tar gzip xz-utils zstd curl ca-certificates \
    qemu-system-x86 seabios qemu-system-gui ncurses-base \
    gcc-mingw-w64-x86-64 gcc-mingw-w64-i686 \
    libwayland-dev libwayland-bin wayland-protocols libxcb1-dev libxkbcommon0 \
    xkb-data x11-utils wayland-utils x11proto-dev libvterm-dev fonts-dejavu-mono python3-pil
git clone https://github.com/assnssters/sf-kernel.git
cd sf-kernel
git submodule update --init --depth 1 -- user/sf-desktop
make -j4
make gui
```

At `sf#`, enter `xstart` to open the desktop. **Alt+Esc** returns to Bash. Enter `exit` on tty1 to shut down. For a serial console, use `make run`. The small `build/sf.img` boots offline and keeps changes in RAM.

The desktop packages are listed in `user/sf-desktop/xfce/ubuntu-26.04.txt` and `user/sf-desktop/plasma/ubuntu-26.04.txt`:

```sh
xargs sudo apt-get install -y --no-install-recommends < user/sf-desktop/xfce/ubuntu-26.04.txt
```

`build.sh` builds the default XFCE image, and `run.sh [gui|console]` launches it. Both accept `SFOS_FS` and `WINDOWS` in the environment.

| Build option | What the image includes |
| --- | --- |
| `DESKTOP=none` | Console only. Skips SF Desktop and its build dependencies. |
| `DESKTOP=xfce` (default) | XFCE4 panel, Xfwm4, Thunar, XFCE terminal and the native SF session. |
| `DESKTOP=native` | Lightweight X11 and Wayland session with Clock, Files, Memory and Terminal. |
| `DESKTOP=plasma` | KDE Plasma 6.6.7, KWin X11, Qt/KDE controls for Win32 and the native session. Requires SFOS. |
| `WINDOWS=off` | Omits the Windows DLLs. Skips both MinGW compilers. |
| `WINDOWS=win64` | The 34 x64 DLLs in the runtime manifest for supported PE32+ programs. Requires x86-64 MinGW. |
| `WINDOWS=wow64` (default) | Adds 32-bit `ntdll`, `kernel32` and `msvcrt` for i386 console programs. Requires both MinGW compilers. |

Combine the options on each `make` invocation, for instance `make -j4 run DESKTOP=none WINDOWS=off`. The packer selects modules from the [runtime manifest](runtime/modules.txt). Desktop images also build the selected Wine applications from source when Windows support is enabled. `make clean` removes kernel build outputs and `sfrun`. Persistent volumes and default raw images live under `state/`.

## SFOS, XFCE and KDE Plasma

Build [SFOS](https://github.com/assnssters/sfos#build-and-boot) in `../sfos` for the default `SFOS_FS=../sfos/build/sfos.ext4`, or download the 1 GiB filesystem below. Keep the `.ext4.gz` suffix on the compressed file.

```sh
curl -fLO https://github.com/assnssters/sfos/releases/download/v1.1.0/sfos-v1.1.0-amd64.ext4.gz
echo '77c16363063ae079ba41ae4a74d59d0b9672510ac35e2555a3e66bd85d5e9489  sfos-v1.1.0-amd64.ext4.gz' | sha256sum -c -
export SFOS_FS="$PWD/sfos-v1.1.0-amd64.ext4.gz"
make -j4 sfos-gui
```

`make sfos` opens a serial console. The first boot copies the seed to `state/sfos/rootfs.ext4`. Later boots reuse that volume, including installed packages and files. Set `SFOS_DIR` to choose a separate machine. At `sfos#`, use `apt update`, `apt install -y file` and `dpkg --audit` to manage packages. `/tmp` is in RAM.

For XFCE, `DESKTOP=xfce` is the default. `make xfce-image` builds the boot disk and `make xfce-gui` or `make xfce-console` starts it. The first build copies the seed to `state/xfce/rootfs.ext4`, adds the staged XFCE runtime under `/opt/xfce`, and reuses that volume afterwards. `make sfos-gui` is the same as `make xfce-gui` for this desktop.

For Plasma, install the [additional packages](https://github.com/assnssters/sf-desktop/blob/main/docs/plasma.md) on the host and build the desktop from pinned KDE sources.

```sh
xargs sudo apt-get install -y --no-install-recommends < user/sf-desktop/plasma/ubuntu-26.04.txt
make -j4 plasma-image DESKTOP=plasma
make plasma-gui DESKTOP=plasma
```

Enter `xstart` at `sfos#`. Open **Terminal** from the panel or use **Kickoff** to find applications. Plasma defaults to 1280×800 at 96 DPI with 2304 MiB of guest RAM. Startup can take several minutes under QEMU TCG. For another resolution, use `xstart --resolution 1600x900`. After leaving Plasma, `/.sfgui/xstart` starts the native desktop.

The first desktop build estimates the extra space from the staged files and leaves ext4 working room. Subsequent launches reuse `state/xfce/rootfs.ext4` or `state/plasma/rootfs.ext4`. To install an updated desktop alongside the current one, choose a new `XFCE_DIR` or `PLASMA_DIR` for both commands. See the [desktop guide](docs/desktop.md) for window controls and session details.

## Raw disk and USB

With the SFOS seed and desktop packages above, build one writable disk and boot it as USB. After `exit` on tty1, boot the same disk as IDE.

```sh
make -j4 raw DESKTOP=xfce WINDOWS=wow64
make raw-usb DESKTOP=xfce SF_GUI=1
make raw-run DESKTOP=xfce SF_GUI=1
```

- The default output is `state/raw/sfos-$(DESKTOP).img`. Use `RAW_IMAGE=/path/to/sfos.img` on all three commands to choose a different file. `make raw` refuses to overwrite an existing image. The two launch targets use the existing disk directly. Omit `SF_GUI=1` for serial use.
- `RAW_ROOT` defaults to `SFOS_FS`. Each build reads a fresh seed. You can use a stopped ext4 volume for a customized image. The [disk builder](tools/disk.py) writes an MBR, the kernel, an ext2 boot archive, a FAT32 partition and a writable third partition for `/`.
- For a console-only disk, use `make -j4 raw DESKTOP=none WINDOWS=off` and `make raw-usb DESKTOP=none`. A desktop disk with a 1 GiB seed is about 1.81 GiB.
- For physical media, use a raw image writer in whole-disk mode. This replaces the destination partition table and contents. Boot requires an x86-64 legacy BIOS with EDD and 512-byte sectors. The [firmware I/O path](arch/x86_64/media.c) uses the drive selected at boot. USB storage and IDE were verified in QEMU. Physical hardware remains unverified, UEFI-only boot is unsupported and graphical output requires a compatible Bochs VBE display.

## Run Windows programs

Supply your own program and any application-specific DLLs. To run a console program, build the Windows runtime first.

```sh
make -j4 winapi
python3 tools/winapi.py --check /path/to/program.exe
python3 tools/winapi.py --delay --check /path/to/program.exe
./sfrun -r /path/to/rootfs.tar.gz --wine build/wine/bundle -- program.exe --version
```

`sfrun` passes the arguments to the guest, keeps stdout and stderr separate and returns the program's exit status. The Windows runtime is built into the boot archive and loaded from `/Windows/System32`. For i386 imports, use `python3 tools/winapi.py build/root/Windows/SysWOW64 --check /path/to/program.exe`.

For a graphical x64 program, use `make xfce-gui WIN_APPS='/path/to/program.exe /path/to/plugin.dll'`, `make plasma-gui WIN_APPS=...`, or pass the same `WIN_APPS` to `make raw DESKTOP=plasma`. Start the desktop and run `/Windows/Apps/program.exe` in Terminal. `C:\Apps` maps to `/Windows/Apps`, `C:\Windows\System32` to `/Windows/System32`, `C:\Users\root` to `/root` and `Z:\` to `/`.

SF compiles [selected Wine 11.0 sources](third_party/wine/README.md) into its DLLs for command-line parsing, paths, text conversion, formatting, bitmaps, rectangles and message boxes. SF handles PE loading, NT calls and process management. On Plasma, `BUTTON`, single-line `EDIT`, `STATIC` and supported `MessageBox` layouts use real Qt and KDE widgets. Wine's `inetcpl.cpl` opens its General, Security, Content and Connections pages; a WPAD change survives reopening, while Cancel discards an unapplied change. Wine's `systeminfo.exe` runs against a local, read-only `ROOT\CIMV2` provider and reports the guest OS ABI, CPU model and clock, memory, boot time, DHCP state and adapter IP from SF Kernel. Hotfix and page-file enumerations are empty; unsupported hardware fields are omitted. `tools/winapi.py --delay --check` checks static imports and Wine's delay-loaded symbols; import matching checks availability, not behavior. An application can still depend on unsupported behavior.

The guest's Wine `cmd.exe` has been exercised with redirected output, pipelines, `for /f` over ANSI and `/u` UTF-16 command output, and `mklink`. MSVCRT `_wpopen` supports reading and writing, including UTF-16 decoding, EOF reporting and child exit status. Build the separate Linux-host Wine 11.0 runtime and the pinned-source Wine programs with:

```sh
make -j4 wine-runtime WINE_HOME=/opt/wine-stable
./sfrun -r /path/to/rootfs.tar.gz --wine build/wine/bundle -- program.exe --help
./sfrun -r /path/to/rootfs.tar.gz --wine build/wine/bundle --plasma
```

`WINE_HOME` must be a Wine 11.0 installation. `make wine-apps` builds the selected Windows programs from the pinned source in `third_party/wine`; `WINE_BUILD` selects their build directory and the resulting runtime bundle. The bundle keeps Wine's Linux libraries separate from the guest WinAPI DLLs.

For `DESKTOP=plasma` images with Windows support, the same source build supplies 31 Windows programs in Kickoff and four Control Panel modules. EXEs go into `/Windows/Apps` and CPLs into `/Windows/System32`; console tools run in the native SF terminal. See the [compatibility table](docs/windows.md) for import counts, tested behavior and remaining gaps. The repository does not store compiled Wine application binaries.

The [service manager](kernel/scm.c) supports local, separate-process Windows services through ADVAPI32. It stores service definitions on the writable volume and handles automatic startup, control requests and shutdown. Registry changes are stored on the writable guest volume; without one, registry state is volatile.

## Other Linux environments

`make boot` accepts a root directory, a tar archive, an ext2/3/4 filesystem or `.ext4.gz`. Supply the guest's interpreter and libraries in that root. Use the same `ROOTFS` and `BOOT_DIR/rootfs.ext4` path to keep writes between boots. Other inputs are imported again on each run.

```sh
make boot ROOTFS=/path/to/rootfs.tar.gz CMD="/bin/sh -c 'uname -a && id'"
tools/mkrootfs.sh /path/to/rootfs.tar.gz state/linux/rootfs.ext4
make boot BOOT_DIR=state/linux ROOTFS=state/linux/rootfs.ext4
make app APP=/path/to/static-elf
```

`make sfrun` builds a separate Linux host runner. `./sfrun -r /path/to/rootfs.tar.gz -0 -- /bin/sh` uses the host kernel, CPU, network and permissions. The runner provides path and syscall compatibility without isolation. For AArch64, follow the [ARM64 guide](docs/arm64.md) and run `make arm64`.

## Networking and process policy

SFOS uses [DHCP and IPv4](docs/network.md) with `SF_NIC=virtio`, `e1000` or `rtl8139`. `SF_DNS` selects a resolver. `SF_CA_BUNDLE` supplies a PEM bundle for guests missing public roots. `SF_POLICY=policy.json` embeds [audit or enforcement rules](docs/policy.md) for Linux and Windows processes. The permissions cover storage, networking, executable memory, mounts, registry writes, service control and screen capture.

## Configuration and documentation

The kernel boot options and init command line live in `/.sfroot` and `/.sfargs`. They cover `sf.strace=1`, `sf.quiet=1`, `sf.exe` and `sf.exe.stdin`. See [sfos.conf(5)](docs/man/sfos.conf.5).

Man pages live in [docs/man](docs/man):

```sh
man -l docs/man/sfos.1
man -l docs/man/xstart.1
man -l docs/man/sfrun.1
man -l docs/man/sfos.conf.5
```

The guides under `docs/` cover the [architecture](docs/architecture.md), [desktop](docs/desktop.md), [networking](docs/network.md), [process policy](docs/policy.md), [Windows runtime](docs/windows.md) and [ARM64 port](docs/arm64.md).

## Implementation and limits

The [BIOS loader](arch/x86_64/boot.S) enters a C and assembly kernel. The [VFS](kernel/vfs.c) loads the boot archive and mounts persistent storage through lwext4. The [ELF loader](kernel/exec.c) handles static binaries, PIE and `PT_INTERP`. The [PE loader](kernel/pe.c) maps sections, applies relocations, resolves imports and initializes the PEB, TEB and TLS. Runtime DLLs call the [NT subsystem](kernel/nt.c).

Both QEMU targets use one CPU. The kernel has 64 task slots, 64 descriptors per table, a 512 KiB user stack and 191-byte paths. The x86-64 allocator tracks up to 3 GiB. ext4 journaling is disabled. Linux and Windows API coverage is partial. Graphical Windows controls require x64 and Plasma. Plasma uses X11 and software rendering. The native session implements a [subset of X11 and Wayland](docs/desktop.md#implementation-and-limits).

The tree includes [lwIP](third_party/lwip/), [lwext4](third_party/lwext4/LICENSE), [musl math](third_party/musl-math/COPYRIGHT), [nanoprintf](third_party/nanoprintf.h) and [Wine under LGPL-2.1-or-later](third_party/wine/COPYING.LIB). Desktop notices are in `/.sfgui/NOTICES`.
