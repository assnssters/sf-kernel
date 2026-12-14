# Running WinMNG on SFOS

Use the Windows AMD64 executable and a fresh SFOS 1.1 volume. From the kernel checkout run

```sh
make -j8 build/sfos/boot.img
SF_FORWARD=8765:8765 WIN_APPS=./winmng.exe ./run.sh sfos
```

In the guest, run

```sh
cd /Windows/Apps
./winmng.exe
```

Follow the first-run prompts, then open `http://127.0.0.1:8765/` on the host. `SF_FORWARD` maps one host TCP port on loopback to the guest port. Without it, the guest can still use the network and access its own server. Ctrl+C returns to Bash. Use `exit` on tty1 to flush the volume and shut down.

For an existing installation with WinMNG on the volume, omit `WIN_APPS`. `SFOS_DIR` selects the directory containing `rootfs.ext4`. `SFOS_FS` selects the initial image for new volumes. The supplied program and guest data stay outside the repository.

## Run WinMNG in SF Desktop

Start the graphical session from the host with the same SFOS volume and profile. If the WinMNG service already owns port 8765, run `sc.exe stop WinMNG` in the guest before launching the interactive copy.

```sh
SF_GUI=1 SF_FORWARD=8765:8765 WIN_APPS=./winmng.exe ./run.sh sfos
```

At `sfos#` run `cd /Windows/Apps` followed by `xstart terminal`. The new Bash window inherits the directory. Run these commands in that window.

```sh
tty
stty size
./winmng.exe
```

Press **Ctrl+Alt+T** for a second window. Run `tty`, then `cat` and press **Ctrl+C**. The second shell should return to its prompt. On the host, sign in at `http://127.0.0.1:8765/` and open Monitor. Use **Alt+Tab** to return to the first window and **Ctrl+C** to stop WinMNG. `tty` should print the original PTY name. **Alt+Esc** returns to the text console.

![QEMU VGA with WinMNG on /dev/pts/0 and the Bash prompt after interrupting cat on /dev/pts/1](winmng-terminal.png)

The [graphical check](../tools/winmng_display.py) drives the QEMU keyboard on the second boot. After interrupting `cat` it logs in, compares the server's 717×538 JPEG with the 1024×768 VGA frame above and logs out. It then stops WinMNG, compares the rendered `tty` output before and after the run, and checks both Terminal clients exited successfully. The next console and service launches reuse port 8765.

## Run WinMNG as a Windows service

Complete the first run in Bash, then stop the console instance with Ctrl+C to release port 8765. Register the service once, from the guest. Keep the space after `binPath=` and the single quotes around the Windows command line.

```sh
sc.exe create WinMNG binPath= 'C:\Apps\winmng.exe --windows-service --root C:\Users\root\.winmng'
sc.exe qc WinMNG
sc.exe start WinMNG
sc.exe interrogate WinMNG
sc.exe query WinMNG
```

`4 RUNNING` and a nonzero PID indicate that WinMNG reported readiness. Open `http://127.0.0.1:8765/` on the host. The service runs in a separate session with `C:\Windows\System32` as its working directory and standard streams connected to `/dev/null`. It has no console scope, so it cannot attach to your terminal, open `CONIN$`, reach a graphical PTY or open `/dev/console` through a raw device path. The display VT still determines which screen Monitor can capture. See `/root/.winmng/winmng.log` for application errors. A second live listener on the same port can cause Winsock error 10048.

```sh
sc.exe stop WinMNG
sc.exe start WinMNG
sc.exe query
sc.exe config WinMNG start= auto
sc.exe qc WinMNG
exit
```

`stop` waits for `1 STOPPED` with PID 0. The next `start` gets a fresh PID and can reuse the port immediately. `config` changes the startup setting for the next boot. You can also add `start= auto` to the original `create` command. Check `qc` for `START_TYPE: 2`. SFOS stores definitions in `/Windows/System32/config/SFServices` on the guest volume.

On the next `./run.sh sfos`, use the same volume and port forwarding. Pass `WIN_APPS` again if it supplied the EXE. In the guest, run `sc.exe query WinMNG` and wait for `4 RUNNING` before opening the URL. Automatic services start alongside the terminal sessions. A missing executable leaves its service stopped with error 2. Direct `./run.sh exe` launches and boots with a `CMD` other than `/.sfinit` skip automatic startup.

Use `sc.exe config WinMNG start= disabled` to block starts and `sc.exe config WinMNG start= demand` to return to manual startup, the default. `sc.exe delete WinMNG` removes the registration. Stop the service first so that you can reuse its name once the last open handle closes. Deleting a registration preserves the application's files and profile.

Exiting tty1 sends `SERVICE_CONTROL_SHUTDOWN` to services that accept it, including WinMNG. Services that only accept `SERVICE_CONTROL_STOP` receive that instead. The kernel gives all services a shared five-second grace period, terminates any remaining service processes, then flushes the volume. Look for `[scm] shutdown WinMNG exit=0` on the serial console.

The [local service manager](../kernel/scm.c) supports up to 16 `SERVICE_WIN32_OWN_PROCESS` definitions. It accepts eight additional arguments through `StartService`, independent of the arguments in `binPath`. The dispatcher must connect within 30 seconds. A new checkpoint extends a pending start or stop by 30 seconds. One control can be in flight per service, with a 30-second reply deadline. `pause` and `continue` require support from the service. WinMNG accepts `stop` and `interrogate`. Dependencies, shared processes, custom accounts, driver services and remote management are unsupported.

## Dashboard

Sign in on the host and open the resource manager. Allow one refresh interval for CPU, disk and network rates. The first sample provides the baseline. The Windows runtime gets its data from the guest kernel.

| Data | Guest source |
| --- | --- |
| CPU | `GetSystemTimes` measures idle, kernel and user time. PDH reports `% Idle Time` and `% Processor Time` for `Processor(0)` and `Processor(_Total)` on the single vCPU. `ProcessorInformation` reports the virtual reference clock calibrated at boot. |
| Memory | Physical page totals, per-process resident mappings and private pages. Shared mappings count toward the working set and are excluded from private commit. |
| Disk | Windows volume GUID and `C:\` resolve to the same ext4 volume. `IOCTL_DISK_PERFORMANCE` counts successful block transfers and their elapsed time, including filesystem metadata. |
| Network | `GetIfTable2` exposes `sf0` byte and packet totals from the active [Ethernet driver](network.md). |
| Processes | Toolhelp snapshots group threads by PID across ELF and PE images. Process queries supply CPU times, memory and the `SF\root` identity. |

The process list can include `.sfinit`, the Bash sessions and `winmng.exe`. In service mode, compare its PID with `sc.exe query WinMNG`. `OpenProcess` on other processes supports queries and synchronization. Reading another process's memory, modifying it and terminating it through these handles are unsupported.

## File Manager

Sign in and open `http://127.0.0.1:8765/file_manager`. Browse `C:\Apps` for the supplied executable, `C:\Windows\System32` for the runtime DLLs and `C:\Users\root` for the profile. For a persistent working directory, create a folder under `C:\` and open it in Bash under `/Windows`. For example, `C:\SfFiles` appears at `/Windows/SfFiles`.

The [File Manager check](../tools/winmng_files.py) uses the running application's HTTP API. It exercises the following operations on a temporary volume.

| Operation | Evidence |
| --- | --- |
| Create, edit, pick, search and rename | UTF-8 text and the name `Đã lưu 🌏.txt` survive a nested copy, a move and a reboot. |
| Upload and download | A 262,148-byte multipart upload matches the downloaded bytes. The range `65529-131079` returns HTTP 206, the expected `Content-Range` and the exact slice. |
| Properties | The copied directory contains 262,164 bytes. Total space agrees with the drive listing and free space is positive. |
| ZIP, TAR and TAR.GZ | Each transfer reports a space estimate and completes at 100%. Python reads the downloaded archive and checks both files. WinMNG extracts the archive and the test compares the files again, then clears the completed transfers. |
| Recursive deletion | The test removes the source tree after copying it. On the second boot it removes the entire test directory and checks the parent listing. |

`GetFinalPathNameByHandleA/W` normally returns a DOS path beginning with `\\?\`. The supplied WinMNG build compares Rust path prefixes against ordinary drive letters when looking up disk space. SF returns ordinary DOS paths for this call when the flags are zero and the executable basename is `winmng.exe` (case-insensitive). Renaming the executable disables this adjustment. Explicit NT, GUID and volume-relative queries retain their requested formats.

The [NT file tests](../tests/winfiles.c) also exercise `CopyFileEx` callbacks, sharing conflicts, delete-on-close and directory handles. `NtQueryDirectoryFile` supports synchronous, unfiltered scans with classes 1, 2, 3 and 37. Relative `NtOpenFile` calls can reopen the parent using an empty name. `OBJ_DONT_REPARSE` rejects traversal through links and `FILE_OPEN_REPARSE_POINT` opens the final link itself. This lets recursive deletion remove a link while preserving its target. SF paths are limited to 191 UTF-8 bytes internally. Case folding applies to ASCII letters.

## Monitor

After login, open `/monitor`. The local display in `/api/monitor/list` follows the guest terminal. With the automatic service running on tty1, start `xstart` on tty1 to capture the desktop. `/api/rdp/screenshot` returns a JPEG at the application's default 70% scale.

| Visible screen | VGA | JPEG |
| --- | --- | --- |
| Bash or console instance | 640×480 | 448×336 |
| `xstart` with default settings | 1024×768 | 717×538 |
| `xstart --resolution 1280x800 --scale 125 notes.exe` | 1280×800 | 896×560 |
| tty2 while WinMNG belongs to tty1 | 640×480 | HTTP 503, Win32 access denied |

WinMNG scales the physical framebuffer. For example, at 125% the second desktop above has a 1024×640 workspace, but the JPEG covers all 1280×800 output pixels. The [monitor check](../tools/winmng_display.py) decodes each image and compares it with an independent QEMU `screendump` over a temporary Unix socket. It checks bright text separately from the background, changes terminals, returns to the desktop and exits back to Bash. `SF_QMP` selects the optional local QMP socket in `run.sh`.

The same signed-in client opens `/ws/rdp` in view-only mode with JPEG quality 70, scale 0.7, a target of four frames per second and frame acknowledgements. The first frame covers the desktop. Each subsequent packet carries a rectangle and a JPEG. The test applies each update to the previous frame, opens and closes Applications with the QEMU keyboard and compares the menu area separately. Switching to tty2 must return Win32 error 5 on the existing stream as well as HTTP 503 on a new screenshot request.

The decoded [desktop screenshot](winmng-desktop.png) and [frame with Applications open](winmng-launcher.png) come from the supplied WinMNG build. The [two-terminal image](winmng-terminal.png) is the QEMU VGA reference from the interactive run. A local run writes all three PNGs to `build/`.

GDI reads a rectangle of the visible framebuffer into a 32-bit `BI_RGB` DIB using `SRCCOPY` with optional `CAPTUREBLT`. `COLORONCOLOR` scaling uses nearest-neighbor samples. The [MinGW fixture](../tests/wingdi.c) also checks clipped monitor enumeration, bitmap selection, both row orders, overlap and invalid bounds. [Process policy](policy.md) can deny screen reads independently of terminal visibility. Remote input and audio capture are unsupported.

## Reproducing the check

The optional WinMNG check also uses Python `websockets` 15 or newer. On Ubuntu 26.04 install `python3-websockets`.

```sh
make -j8 test-services
make -j8 test-storage
make -j8 test-policy
make -j8 test-windows SFOS_FS=../sfos/build/sfos.ext4
make -j8 test-winmng WINMNG=/path/to/winmng.exe SFOS_FS=../sfos/build/sfos.ext4
```

You can also use `WINMNG=./winmng.exe ./test-qemu.sh all` to run the complete suite. The script accepts an `SFOS_FS` path to a raw image or an `.ext4.gz` archive. The public CI jobs exercise the MinGW tests. The WinMNG check runs locally when you provide the executable.

`test-services` uses a [MinGW service and controller](../tests/services.c) and a temporary ext4 volume. The `core` CI job runs it without WinMNG. Six boots cover console detachment, access rights, ANSI and Unicode calls, enumeration, control delivery, abnormal exits, timeouts, [policy inheritance](policy.md) and deletion. The automatic startup test fills all 16 registrations and checks shutdown and stop notifications. After unmount, `debugfs` checks the file written by the shutdown handler and the mapped bytes left by a service that timed out. The startup timeout test checks mapped writes again on a fresh file. Logs are in `build/services-*.log`.

`test-winmng` uses a disposable SFOS volume and the executable you supply. It checks imports and `--help`, runs `./winmng.exe` in Bash and generates a temporary first-run password. The test signs in with a fresh cookie jar on each boot, first in console mode and then after automatic service startup. It checks `/api/processes`, two distinct samples from `/api/resource_manager`, traffic in both directions and the redirect back to login after logout. The second process check compares the dashboard PID with the running service.

Both boots exercise the console listener, Ctrl+C, service restarts, HTTP responses and PIDs. The first shutdown leaves WinMNG running to test the shutdown notification. The test verifies that setup does not repeat, the SHA-256 of `config.json` stays the same and `e2fsck -fn` succeeds after each shutdown. The last query after deletion must return 1060. See `build/winmng.log` and `build/winmng-reboot.log` for the guest consoles and the test output for resource samples.

SFOS maps `C:\Users\root` to `/root`, so WinMNG can reuse `/root/.winmng` on existing volumes. The system DLLs are available at `C:\Windows\System32` and the legacy `C:\System32`. Both paths resolve to `/Windows/System32`. `C:\Program Files`, `C:\ProgramData` and the profile's `AppData` directories are writable on the guest volume.

The WinMNG 2 release with SHA-256 `20fa0afd3e33a04e25c29b0e46a9f999cccbfe59cf6a610ca3ce301da09eca25` resolved 288 of 288 distinct imports. Requests to `/` before login returned 303 to `/login`. The login page returned 1,816 bytes. The authenticated dashboard returned 58,097 bytes, File Manager returned 105,099 bytes and Monitor returned 147,422 bytes, each with HTTP 200. Both boots showed six processes, including `winmng.exe` at PID 6 in Bash and PID 2 after automatic startup. PIDs and rates can vary. In one service run the full WebSocket frame and the two launcher transitions had maximum per-channel mean absolute errors of 2.65, 2.78 and 2.64 on a scale of 0–255 against the scaled VGA reference.
