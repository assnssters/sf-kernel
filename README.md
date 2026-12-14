# SF Kernel

**English** · [Tiếng Việt](README.vi.md) · [QEMU test runs](https://github.com/assnssters/sf-kernel/actions/workflows/qemu.yml) · [Releases](https://github.com/assnssters/sf-kernel/releases)

SF boots in QEMU and runs Linux and Windows programs from the same Bash prompt. On x86-64, the kernel selects the ABI from the executable header. Linux ELF64, Windows PE32+ (AMD64) and PE32 (i386) processes run in Ring 3 and share a scheduler, files, pipes and an IPv4 stack. The [ARM64 port](docs/arm64.md) runs Linux AArch64 programs on QEMU `virt`.

The [KDE Plasma image](#kde-plasma-on-sfos) builds the Plasma 6.6.7 shell, panel and applets from KDE sources. This SFOS guest is running Bash, Ubuntu's `xclock` and Win32 Notes under KWin.

![SFOS in QEMU running KDE Plasma, an X11 terminal, xclock and Win32 Notes](docs/plasma-apps.png)

## Build and boot

These commands target the current source tree on Ubuntu 26.04 x86-64. The build uses GNU Make 4.3 or later and Python 3.11 or later. Install `qemu-system-gui` for an interactive desktop. The tests run headless with QEMU TCG.

```sh
sudo apt-get update
sudo apt-get install build-essential binutils linux-libc-dev python3 python3-pil \
    musl-tools gcc-mingw-w64-x86-64 gcc-mingw-w64-i686 qemu-system-x86 qemu-system-gui e2fsprogs dosfstools \
    curl ca-certificates openssl file busybox-static tar gzip xz-utils zstd fakeroot \
    ncurses-base libwayland-dev libwayland-bin wayland-protocols libxcb1-dev \
    libxkbcommon0 xkb-data git x11-utils wayland-utils x11proto-dev libvterm-dev fonts-dejavu-mono
git submodule update --init --depth 1 -- user/sf-desktop
make -j8 all build/shell.img build/sfos/boot.img
./run.sh test
./run.sh gui
```

`./run.sh test` boots the kernel and checks [41 serial markers](docs/serial.log) and the exit status. `./run.sh gui` opens the small offline Bash image. For a serial terminal, use `./run.sh` or `make shell`. At the `sf#` prompt, try `uname -a`, `hello.exe | cat` and, in the QEMU window, `xstart`.

### KDE Plasma on SFOS

Use the [SFOS 1.1 filesystem](#sfos-and-winmng) and the Ubuntu 26.04 host packages below. Run the commands from this checkout.

```sh
xargs sudo apt-get install -y --no-install-recommends < user/sf-desktop/plasma/ubuntu-26.04.txt
make -j4 plasma-image SFOS_FS=/path/to/sfos-v1.1.0-amd64.ext4.gz
make plasma-gui
```

At `sfos#`, type `xstart`. The first launch can take several minutes in QEMU TCG. Click Kickoff and type `calc`, or open Terminal and Notes from the panel. **Alt+Esc** returns to Bash. The Plasma image uses X11, Breeze and Noto at 1280×800 and 96 DPI. KWin manages the Linux and Windows application windows. [Build details and controls](docs/desktop.md#kde-plasma-on-sfos) cover the separate volume and software rendering.

![KDE Kickoff and the SFOS favorites, captured through QEMU VNC](docs/plasma-kickoff.png)

### Desktop and terminals

On the offline Bash and standard SFOS images, `xstart` launches the native [SF Desktop](https://github.com/assnssters/sf-desktop) with Clock (X11), Memory (Wayland) and Notes (Win32). On a Plasma volume, use `/.sfgui/xstart` at the text console for this session. Use `xstart --empty` for the panel and desktop shortcuts. Press **Alt+Space** to search or select the Windows category. Open **Settings** to adjust resolution, scale, effects and wallpaper. Try `xstart --resolution 1280x800 --scale 125`. The [desktop guide](docs/desktop.md) covers applications, workspaces and keyboard controls. Click **Save** in Notes to write `~/Documents/Notes.txt` on SFOS or `/tmp/Notes.txt` on the offline Bash image.

Use `xstart terminal` to open a graphical Bash session. Press **Ctrl+Alt+T** to start another one. Each window has its own working directory, command history and foreground job. Run `tty` to see the device name, or `stty size` to check the grid after maximizing. `exit` closes that shell.

![Two independent Bash windows running on SF Kernel in QEMU](docs/terminals.png)

| Key | Action |
| --- | --- |
| Alt+Space | Search applications and settings |
| Ctrl+Alt+T | Open another Terminal window |
| Alt+1 / Alt+2 | Switch desktops. Hold Shift to move the focused window too |
| Alt+D | Show the desktop or restore the windows it hid |
| Alt+Tab / Alt+Shift+Tab | Cycle through windows on this desktop |
| Alt+Enter / Alt+M | Maximize or restore / minimize |
| Alt+F4 | Close the focused window |
| Ctrl+Alt+F1 through F4 | Switch between the four text consoles |
| Esc | Dismiss a menu, send Esc to the focused Terminal or return to the console |
| Alt+Esc | End the desktop session from Terminal |

Run `sf-xwininfo -root` and `sf-wayland-info` on tty2 to inspect a desktop running on tty1. The terminals share files. Type `exit` on tty1 to flush the volume and shut down.

On both architectures, opening `/dev/ptmx` allocates one of 16 pseudo-terminal pairs. Use `grantpt`, `unlockpt` and `ptsname` to open the slave in `/dev/pts`. Each pair has its own input queue, terminal settings, window size and foreground process group. The [shared guest test](tests/pty.h) runs against musl on x86-64 and glibc on ARM64.

## SFOS and WinMNG

[SFOS 1.1](https://github.com/assnssters/sfos/releases/tag/v1.1.0) is a separate Ubuntu-based filesystem. To start a persistent installation, download the compressed filesystem once or build `../sfos/build/sfos.ext4` in a sibling checkout.

```sh
curl -fLO https://github.com/assnssters/sfos/releases/download/v1.1.0/sfos-v1.1.0-amd64.ext4.gz
echo '77c16363063ae079ba41ae4a74d59d0b9672510ac35e2555a3e66bd85d5e9489  sfos-v1.1.0-amd64.ext4.gz' | sha256sum -c -
./run.sh sfos sfos-v1.1.0-amd64.ext4.gz
```

The first boot creates `state/sfos/rootfs.ext4`. Later boots reuse it, including after `make clean`. `SFOS_DIR` selects a different state directory. `SFOS_FS` selects the seed for a new volume. For a graphical session run `SF_GUI=1 ./run.sh sfos`, then `xstart`. `make sfos` and `make sfos-gui` rebuild the boot disk before starting QEMU.

At `sfos#`, try the following commands. Use `exit` before opening the same volume again.

```sh
apt update
apt install -y hello bc file x11-apps iproute2 pciutils net-tools
dpkg --audit
ip -br a
ip route
lsblk -f
lspci -n
lscpu -ye
ps aux
```

SFOS puts `/.sfbin` at the end of `PATH` so BusyBox commands such as `ip` and `ifconfig` work before installation and distribution packages take priority afterward. The kernel exposes live process, thread, descriptor and memory information in [procfs](kernel/proc.c), block devices, CPU, PCI, framebuffer and network information in [sysfs](kernel/sysfs.c), and device nodes in `/dev`. Hardware reports describe the QEMU guest. The `NETLINK_ROUTE` interface supports read-only link, address and IPv4 route queries.

`make test-apt SFOS_FS=/path/to/sfos.ext4.gz` uses a disposable volume. The [two-boot test log](docs/apt.log) shows Ubuntu repository verification, package installation, `man-db` ownership, `dpkg --audit`, hardware tools and package reinstallation after reboot. The test runs `e2fsck -fn` after each shutdown. On the [Plasma image](#kde-plasma-on-sfos), run `xclock &` in Terminal to try `x11-apps`. The native desktop implements a [smaller X11 subset](docs/desktop.md#implementation-and-limits).

To run a local copy of [WinMNG](docs/winmng.md), start SFOS with a TCP port forwarded to host loopback. Omit `WIN_APPS` if the program already exists on the guest volume.

```sh
SF_FORWARD=8765:8765 WIN_APPS=./winmng.exe ./run.sh sfos
```

Inside SFOS, start the application and follow its first-run prompts.

```sh
cd /Windows/Apps
./winmng.exe
```

Open `http://127.0.0.1:8765/` on the host. Press Ctrl+C to stop the console instance before starting the service on the same port.

For a [graphical WinMNG session](docs/winmng.md#run-winmng-in-sf-desktop), add `SF_GUI=1` to the host command. In SFOS, run `cd /Windows/Apps`, then `xstart terminal`. Run `./winmng.exe` in the new window. Press **Ctrl+Alt+T** to open another shell. You can interrupt a command there while WinMNG continues serving requests in the first window.

![QEMU showing WinMNG listening on port 8765 in one Terminal and an interrupted cat in another](docs/winmng-terminal.png)

### Windows services

Register WinMNG once from the guest Bash prompt. Keep the single quotes and the space after `binPath=`.

```sh
sc.exe create WinMNG binPath= 'C:\Apps\winmng.exe --windows-service --root C:\Users\root\.winmng'
sc.exe start WinMNG
sc.exe query WinMNG
```

`4 RUNNING` and a nonzero PID mean that WinMNG reported readiness. `sc.exe stop WinMNG` waits for `1 STOPPED` and PID 0. You can then restart it immediately.

Run `sc.exe config WinMNG start= auto` to start the service on subsequent SFOS boots. Use `exit` on tty1 to notify running services and flush the volume. Reuse the same volume and pass `WIN_APPS` on each boot if that is how you provided the EXE. Check `sc.exe qc WinMNG` for `START_TYPE: 2` and `sc.exe query WinMNG` for readiness. Use `start= demand` for manual startup (the default), `start= disabled` to block starts or `sc.exe delete WinMNG` to remove the registration.

The [local service manager](docs/winmng.md#run-winmng-as-a-windows-service) supports 16 separate-process service definitions. Services use `/dev/null` for standard streams and have no controlling console. `make test-services` checks the Windows APIs, automatic startup, policy, shutdown writes and timeouts over six boots.

After login, the [WinMNG dashboard](docs/winmng.md#dashboard) shows Linux and Windows processes, CPU usage, RAM, the ext4 volume at `C:\` and traffic on `sf0`. Allow one refresh interval for rates. Open [File Manager](docs/winmng.md#file-manager) to browse `C:\`, edit UTF-8 text, transfer files, inspect folder sizes and work with ZIP, TAR and TAR.GZ archives.

Open [Monitor](docs/winmng.md#monitor) for screenshots or a live view of `xstart`. At 1280×800 with 125% desktop scaling, the default 70% JPEG is 896×560. The automatic service on tty1 can capture the console or desktop while tty1 is visible. Switching to another terminal blocks both new captures and an active stream. The kernel also checks `screen-capture` permission.

Install `python3-websockets` (version 15 or newer) for `make test-winmng WINMNG=./winmng.exe`. This check signs in with a temporary first-run password in console mode and again after automatic service startup on a disposable volume. It compares screenshots and [live JPEG updates](docs/winmng-launcher.png) with QEMU's VGA output and checks resource counters, file contents across reboots, partial downloads, archive contents, recursive deletion, logout, immediate restarts and profile persistence.

## Run Windows programs

`./run.sh exe` launches an AMD64 PE32+ or i386 PE32 file directly in a QEMU guest. It forwards binary stdout and stderr separately and returns the low eight bits of the exit code. A redirected stdin stream is read to EOF before boot and shares the 64 MiB archive limit with the runtime and applications.

```sh
./run.sh exe build/root/bin/hello.exe
printf '[20,22]' | ./run.sh exe ./jq.exe add
WIN_APPS='./plugin.dll' ./run.sh exe ./client.exe
WIN_APPS='./jq.exe ./sqlite3.exe' ./run.sh sfos
```

The launcher uses the SFOS volume when available. Without a volume or seed, `exe` creates a separate `state/sfos/exe.ext4`. `WIN_APPS` adds applications and their DLLs to the boot image for that run. From SFOS you can also run files copied to the volume.

| Windows | Guest filesystem |
| --- | --- |
| `C:\` | `/Windows` |
| `C:\Windows\System32` and `C:\System32` | `/Windows/System32` |
| `C:\Windows\SysWOW64` and `C:\SysWOW64` | `/Windows/SysWOW64` |
| `C:\Apps` | `/Windows/Apps` |
| `C:\Users\root` | `/root` |
| `C:\Program Files` and `C:\ProgramData` | `/Windows/Program Files` and `/Windows/ProgramData` |
| `Z:\` | `/` |

`make winapi` lists exports in the built [runtime](runtime/). Run `python3 tools/winapi.py --check ./example.exe` to check imports by name and ordinal. An executable can resolve every import and still require unsupported behavior. The [Windows suite](tools/windows_test.py) runs the MinGW ABI tests, a software driver, jq, LZ4, Zstandard and three SQLite tools. It verifies file contents after reboot and exercises the host launcher.

`CreateToolhelp32Snapshot` captures process and thread lists with independent cursors. `OpenProcess` on another process accepts query and synchronization rights. Image paths, times, resident and private memory, handle counts, I/O counters and the single-account `SF\root` identity are available through query handles. A wait requires `SYNCHRONIZE`. The [MinGW tests](tests/win11.c) cover both ELF and PE processes and verify that duplicating a handle cannot grant additional rights.

### Windows commands and WOW64

At the guest Bash prompt, `winrun` searches for a Windows executable and returns its exit status. `cmd.exe` also works interactively. Names use ASCII case folding and may omit `.exe`. The search order is the application directory, current directory, System32, Windows and the semicolon-separated Windows `PATH`. Explicit paths stay in the specified directory. The loader checks the file header and rejects ELF programs, renamed ELF files and DLLs with Windows error 193.

```sh
winrun cmd /c ver
cmd.exe /c 'set Greeting=hello world && echo %Greeting%'
winrun tasklist
winrun reg add 'HKCU\Software\SF' /v Theme /d Blue
winrun reg query 'HKCU\Software\SF'
winrun calc '6*7'
xstart terminal --cmd
```

Use `cmd /?` inside Command Prompt for built-ins. `/c` runs a command and exits, `/k` continues interactively and `/q` suppresses prompts. Commands support `%NAME%`, `%CD%`, `%ERRORLEVEL%`, `&`, `&&` and `||`. Use Bash for pipelines, redirection and shell scripts.

| Purpose | Included utilities |
| --- | --- |
| Processes, identity and services | `taskmgr`, `tasklist`, `systeminfo`, `hostname`, `whoami`, `sc` |
| Registry and network | `regedit`, `reg`, `ipconfig`, `getmac` |
| Files and text | `explorer`, `tree`, `more`, `find`, `findstr`, `fc`, `attrib`, `xcopy`, `where`, `notepad` |
| Other | `timeout`, `calc` |

These commands cover a subset of Windows options. `findstr` uses literal matching, `more` streams text, `xcopy` copies a single file and `calc` evaluates one operation on two integers. The registry lasts until reboot. In a desktop session `taskmgr`, `regedit`, `explorer` and `calc` open Win32 windows without arguments. `notepad.exe FILE` opens the Notes editor there and displays the file on the text console.

The [i386 runtime](runtime/i386/) supplies `ntdll`, `kernel32` and `msvcrt` for a subset of 32-bit console applications. Use `python3 tools/winapi.py build/root/Windows/SysWOW64 --check ./example32.exe` for its imports. `make test-wincli` exercises HIGHLOW relocation, Unicode arguments and files, TLS callbacks, a suspended thread, an x64 child and the command tools. The GUI runtime and software driver are AMD64 only.

### Windows console programs

`CONIN$` and `CONOUT$` follow the controlling console or graphical PTY even when Bash redirects a standard stream. [Console handles](docs/desktop.md#windows-console-handles) retain their direction and access rights through duplication and inheritance. `ReadConsoleW` and `WriteConsoleW` convert between UTF-16 and the terminal's UTF-8 byte stream. `GetConsoleScreenBufferInfo` reports the current grid size.

`AttachConsole`, `FreeConsole` and `GetConsoleProcessList` support process attachment, detachment and enumeration. Attachment is limited to the originating terminal session and display VT; raw `Z:\dev\pts\N`, `/dev/console` and VT paths cannot bypass the same boundary. An attached child keeps explicit non-null standard handles, while missing streams are connected to its console. A detached process or SCM service cannot attach to an unrelated session or open a physical console behind redirected streams.

`CreateProcessW` supports `DETACHED_PROCESS` and `CREATE_NO_WINDOW` for running children without the parent's console. Use `STARTF_USESTDHANDLES` to redirect a child to files or pipes. Missing standard streams return `NULL` from `GetStdHandle`. The [PE regression](tests/windows.c) checks attachment errors, console process lists, same-PTY access, rejection of another PTY and VT, pipe output across Ctrl+C, and process lifetime after its main thread exits.

### Windows file operations

`CreateFileA/W` checks read, write and delete sharing in both directions across Windows processes and hard links. An open for attributes alone reserves no access. `DuplicateHandle` can reduce file rights while the original sharing restrictions stay in force. Redirection through `STARTUPINFO` preserves the selected rights for each standard stream, including append-only output.

`CopyFileExA/W` reports progress in 64 KiB chunks. `PROGRESS_STOP` keeps the partial file, `PROGRESS_CANCEL` removes it and `PROGRESS_QUIET` suppresses further callbacks. `NtQueryDirectoryFile` returns batches of UTF-16 names. Duplicates share a cursor and reopening a directory starts an independent scan. [The Windows tests](tests/winfiles.c) cover relative opens after a parent rename and deleting a symbolic link without deleting its target.

Ordinary deletion marks an open name as pending until the last open closes. A POSIX disposition removes the name when the requesting open and its duplicates close. Existing handles can still read, write and resize the file. `make test-storage` checks that writes reach surviving hard links on ext2, ext3 and ext4 and that a replacement file stays independent. After the last link disappears, SF keeps the open file in RAM, subject to the 128 MiB cache limit and available memory.

### Windows shared memory

`CreateFileMappingA/W` creates a [section](kernel/section.c) backed by a file or by zeroed RAM (`INVALID_HANDLE_VALUE`). Another process can call `OpenFileMappingA/W` by name or use an inherited or duplicated handle. Names are case-sensitive. Plain names and `Local\` refer to the current terminal session. `Global\` spans sessions. Closing the last handle frees the name. Existing views stay mapped until unmap or process exit.

Independent mappings of the same file share pages across processes and hard links. `ReadFile` and `WriteFile` see the shared data. `FILE_MAP_COPY` gives the caller a private page on the first write, including writes from `ReadFile`. `FlushViewOfFile`, unmapping a writable shared view and process exit write changed shared pages back to the file. To request a disk flush, follow `FlushViewOfFile` with `FlushFileBuffers` on the file handle.

You can rename the mapped file or its parent directory. SF blocks deletion, replacement and truncation below the largest active section until its handles and views close. Extending a file fills the new bytes with zeros.

SF supports `SEC_COMMIT` with `PAGE_READONLY`, `PAGE_READWRITE` and `PAGE_WRITECOPY` up to 128 MiB per section. View offsets and fixed `MapViewOfFileEx` addresses must be 64 KiB aligned. Executable views, `SEC_IMAGE` and security descriptors are unsupported. `make test-windows` checks the data after reboot. `make test-policy` checks [disk-write restrictions](docs/policy.md) on named and inherited sections.

## Linux filesystems and standalone programs

`make boot` accepts a Linux root directory, a flat tar archive (including `docker export`), gzip, xz or zstd compressed tar, a raw ext2/3/4 filesystem or `.ext4.gz`. A root filesystem supplies its own ELF interpreter and libraries. The default [init](user/init.c) tries Bash, sh and BusyBox. `CMD` overrides init with a program and arguments. Use a shell for pipelines or redirection.

```sh
curl -fL https://dl-cdn.alpinelinux.org/alpine/v3.21/releases/x86_64/alpine-minirootfs-3.21.3-x86_64.tar.gz -o alpine.tar.gz
make boot ROOTFS=alpine.tar.gz CMD="/bin/sh -c 'uname -a && apk --version'"
tools/mkrootfs.sh alpine.tar.gz state/alpine/rootfs.ext4
make boot BOOT_DIR=state/alpine ROOTFS=state/alpine/rootfs.ext4
```

Using the same path for `ROOTFS` and `BOOT_DIR/rootfs.ext4` preserves writes. Other inputs are imported on each run. `/tmp` lives in RAM. Set `OPTIONS=sf.strace=1` to log unimplemented Linux syscalls.

For a single executable as PID 1, use `make app APP=build/root/bin/glibc` or `make app APP=build/root/bin/client.exe DLLS=build/root/bin/plugin.dll`. `make app-screenshot APP=build/root/bin/window.exe` captures the framebuffer.

### Native Linux runner

`make sfrun` builds a separate x86-64 Linux runner. It runs ELF binaries and scripts as an ordinary host user. Both the ptrace and SIGSYS backends use the host CPU, kernel and network. `-0` emulates guest UID/GID 0. Bind mounts expose host paths and guest changes to them persist. This runner provides path and syscall compatibility without security isolation.

```sh
make -j8 sfrun
mkdir -p share
./sfrun -r alpine.tar.gz -b "$PWD/share:/share" -w /root -0 -- /bin/sh
./sfrun --backend sigsys --image state/alpine/rootfs.ext4 -- /bin/cat /etc/os-release
```

The image backend locks the volume, extracts a temporary tree, then writes changes back and calls `fsync`. See the [six-rootfs matrix](docs/distros.md) and [interoperability test](tools/interop.py).

## Networking, TLS and process policy

- [Networking](docs/network.md) uses one lwIP stack for Linux sockets and Winsock. On x86-64, choose `SF_NIC=virtio` (default), `SF_NIC=e1000` or `SF_NIC=rtl8139` with `make boot`, `make sfos` or `./run.sh sfos`. `make test-nics` checks both ABIs on all three adapters.
- In Alpine, run `busybox ifconfig -a` and `busybox route -n` to inspect `lo`, `sf0`, traffic counters and IPv4 routes. Windows exposes `sf0` through `GetAdaptersAddresses` and `GetIfTable2`. Both ABIs support scatter/gather UDP and `FIONREAD`. Linux also supports Unix-domain streams and datagrams with descriptor passing.
- External guests get IPv4, a gateway and DNS via DHCP. `SF_DNS=IPv4[:port]` overrides the resolver. The optional port applies to the kernel resolver. Raw IPv4 supports protocols 1–254. QEMU user networking limits external traffic.
- When the guest lacks a CA bundle, the packer supplies distribution-selected Mozilla roots. Set `SF_CA_BUNDLE=/path/to/roots.pem` when packing to supply a PEM bundle, or use an empty value to disable the fallback. `make test-tls` checks trusted HTTPS and rejection of incorrect hostnames and untrusted issuers.
- [Process policy](docs/policy.md) applies executable-specific rules to both ABIs. Use `SF_POLICY=policy.json ./run.sh sfos` with `audit` or `enforce`. Restrictions accumulate across fork, threads, exec and service launches. The permissions cover disk writes, IPv4, raw sockets, writable executable pages, mounts, registry changes and Windows service control.

## ARM64

```sh
sudo apt-get install gcc-aarch64-linux-gnu libc6-dev-arm64-cross binutils-aarch64-linux-gnu qemu-system-arm
make -j8 test-arm64
make arm64
```

The [ARM64 guide](docs/arm64.md) covers custom programs and Alpine. The port boots at EL1 with a PL011 serial console, GICv2 and legacy VirtIO MMIO. The Linux tests run at EL0 and cover dynamic linking, signals, fork isolation, pthreads, UDP, DHCP and ext4 writeback. The [child exit test](tests/child_signal.h) runs on both x86-64 and ARM64. It checks that a shell can receive `SIGCHLD` before or during `sigsuspend`, read the exit status with `waitpid` and recover its original signal mask.

## Automated verification

Run `./test-qemu.sh` for all three suites, or choose one. [GitHub Actions](.github/workflows/qemu.yml) runs them independently on pushes to `main`, pull requests and manual dispatch. It retains serial logs and screenshots for 14 days.

| Command | Checks |
| --- | --- |
| `./test-qemu.sh core` | x86-64 kernel, Bash, sfsh, PE32, Windows commands, PS/2, storage, rootfs formats, Linux sockets, Winsock, services, policy, HTTPS and desktop |
| `./test-qemu.sh arm64` | Static and dynamic AArch64 programs and the persisted ext4 file |
| `./test-qemu.sh sfos` | Desktop on SFOS, Windows ABI, upstream executables, reboot and host launcher |
| `WINMNG=./winmng.exe ./test-qemu.sh sfos` | Also run your local WinMNG build on a temporary volume |
| `make test-plasma PLASMA_DIR=build/plasma-test SFOS_FS=/path/to/sfos.ext4.gz` | Separate KDE test with VGA, PS/2, Kickoff search, Win32 input, Terminal resize and a second session |

`JOBS` sets build parallelism. The suites run one guest at a time locally. Logs are in `build/qemu-*.log` and captures in `build/*.png`. The SFOS suite uses `SFOS_FS` or `../sfos/build/sfos.ext4` if available. Otherwise it downloads and checks the SHA-256 of SFOS 1.1. Downloads are cached under `SF_CACHE` or `~/.cache/sf-kernel`. `make test` adds the distribution matrix and native backends. Provide `DOCKER_EXPORT=/path/to/alpine.tar` for the Docker export check.

## Implementation and limits

The [BIOS boot sector](arch/x86_64/boot.S) loads a freestanding C and assembly kernel. The [VFS](kernel/vfs.c) reads an ext2 boot archive and mounts optional persistent storage through lwext4. The [ELF loader](kernel/exec.c) handles static binaries, PIE and `PT_INTERP`. The [PE loader](kernel/pe.c) maps sections, relocates images, resolves imports and sets up the PEB, TEB and TLS. SF DLLs call the [NT subsystem](kernel/nt.c).

Both QEMU targets use one CPU. The kernel has 64 task slots, 64 descriptors per table, a 512 KiB user stack and 191-byte paths. The x86-64 page allocator tracks up to 3 GiB of RAM. The Linux and Windows APIs are partial. Windows executables, the graphical desktop and the in-process software driver are x86-64 guest features. Complete SEH, Windows hardware drivers, full X11 and Wayland toolkit compatibility and physical boards remain unsupported. Registry and tmpfs contents are volatile. The ext4 implementation runs without journaling.

The tree includes [lwIP](third_party/lwip/), [lwext4](third_party/lwext4/LICENSE), [musl math](third_party/musl-math/COPYRIGHT), [nanoprintf](third_party/nanoprintf.h), [Wine 11.0 argument parsing](third_party/wine/) and a [WinUI title bar reference](third_party/winui/). Desktop images include distribution notices in `/.sfgui/NOTICES`.
