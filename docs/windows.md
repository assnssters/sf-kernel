# Wine programs on SF Kernel

[Tiếng Việt](windows.vi.md)

`make wine-apps` builds 31 EXEs and four CPLs from Wine 11.0 commit `db11d0fe6a169c457e23d007e20404643d067aa8`. The sources and resources are in `third_party/wine/programs` and `third_party/wine/dlls` with their upstream notices and LGPL license. `DESKTOP=plasma WINDOWS=win64` or `WINDOWS=wow64` includes them in the boot archive and adds EXE launchers to Kickoff. `WINDOWS=off` omits them.

These programs run through SF's PE loader and WinAPI DLLs. Linux host sessions launched with `sfrun --wine` use a separate Wine bundle; results from that bundle do not establish SF Kernel compatibility.

The PE loader converts an absolute Unix executable name to its DOS path in Windows startup arguments and the command line. This lets Wine CMD read `/c` correctly when launched as `/Windows/Apps/cmd.exe` from Bash or Plasma. An x86-64 QEMU snapshot passed the CRT boundary probe and nested UTF-16 `for /f` command after this fix; the ARM64 Linux shell also booted and exited cleanly.

The current audit matches **2199/2642 static imports** and **97/163 delay imports**. Of 35 targets, 26 have all static imports and 23 have all static and delay imports. Matching a name does not establish correct behavior. Reproduce the audit after building the runtime and applications:

```sh
make -j4 winapi wine-apps
python3 tools/winapi.py --delay --check build/wine/apps/*.exe build/wine/apps/*.cpl
```

The audit currently exits with status 1 because imports remain missing. The table records only the behavior exercised so far. A dash means no delay imports were found.

| Target | Static imports | Delay imports | SF guest behavior exercised |
| --- | --- | --- | --- |
| `attrib.exe` | 40/40 | — | File attributes |
| `cmd.exe` | 183/183 | — | Redirection, pipes, ANSI/UTF-16 `for /f`, `mklink` |
| `control.exe` | 15/15 | — | Opening CPLs |
| `dxdiag.exe` | 50/50 | — | Import audit only |
| `explorer.exe` | 125/182 | 15/36 | Missing imports; not validated |
| `fc.exe` | 45/45 | — | File comparison |
| `find.exe` | 41/41 | — | Text search |
| `findstr.exe` | 41/41 | — | Text search |
| `hostname.exe` | 20/20 | 1/1 | Guest hostname |
| `ipconfig.exe` | 28/28 | — | Adapter/DHCP/IP output |
| `msiexec.exe` | 67/80 | — | Missing MSI runtime; not validated |
| `netstat.exe` | 45/45 | — | Connection output |
| `notepad.exe` | 80/127 | — | Missing imports; not validated |
| `ping.exe` | 38/38 | — | Loopback and timeout to `192.0.2.1` |
| `reg.exe` | 74/74 | 1/1 | Import audit only |
| `regedit.exe` | 95/95 | 66/109 | `/e` registry export; GUI not validated |
| `sc.exe` | 40/40 | — | Usage output only |
| `sort.exe` | 51/51 | — | Sorting input |
| `systeminfo.exe` | 45/45 | — | Local read-only WMI OS/CPU/RAM/network data |
| `taskkill.exe` | 48/48 | — | Usage output only |
| `tasklist.exe` | 47/47 | — | Process list |
| `taskmgr.exe` | 105/172 | — | Missing imports; not validated |
| `timeout.exe` | 20/20 | — | Console delay |
| `uninstaller.exe` | 56/56 | 5/6 | Missing delay import; not validated |
| `where.exe` | 39/39 | — | Program lookup |
| `whoami.exe` | 42/42 | — | Guest user |
| `winecfg.exe` | 134/204 | — | Missing imports; not validated |
| `winefile.exe` | 111/186 | — | Missing imports; not validated |
| `winver.exe` | 14/14 | — | Window focus/visibility still needs validation |
| `wordpad.exe` | 122/187 | — | Missing imports; not validated |
| `xcopy.exe` | 73/73 | — | File copying |
| `appwiz.cpl` | 87/87 | 0/1 | Qt/KDE dialog; MSI installation unavailable |
| `desk.cpl` | 49/65 | — | Missing imports; not validated |
| `inetcpl.cpl` | 61/61 | 9/9 | Four pages, Apply/Cancel, reopening WPAD settings |
| `joy.cpl` | 68/101 | — | Missing imports; not validated |

CRT checks cover CRLF across output-buffer boundaries, repeated CR, trailing CR, UTF-16 BOM and surrogate pairs, binary reads, EOF, seek/tell, and `_wpopen` read/write and child exit status. The probes remain outside the source tree.

A private writable SFOS image passed a WinSock TCP request/response with a host listener. Enforce policy blocked socket creation for the restricted executable with `WSAEACCES`. Proxy server, bypass list, PAC URL and WPAD flags written through `InternetSetOptionW` were read back through `InternetQueryOptionW` after shutdown and a second QEMU boot. This verifies stored configuration; PAC execution and WPAD discovery have not been exercised.

Stricter GUI checks require a mapped desktop and panel, painted wallpaper, and removal of application windows after their processes exit. The native SF guest paints the wallpaper but has not passed panel readiness. A 600-second diagnostic trace saw applet initialization advance through digital clock and show-desktop, and a 900-second run with the production `xstart` still left the panel window unmapped (`map=0`, `1280x62+0+738`). Heap deallocation was made linear in the number of adjacent free blocks instead of scanning the whole allocator, but the longer run did not establish that the heap was the cause. The same staged image maps both desktop and panel under Linux host `sfrun`; that comparison does not validate SF's display path. Earlier API and focus checks alone do not establish complete Plasma rendering.

`appwiz.cpl` still lacks `msi.dll!MsiInstallProductW`. Certificate management returns `ERROR_NOT_SUPPORTED`; URL cache clearing does not manage a persistent cache. Picker cancellation, service control, task termination, audio and USB need further behavior tests. The Qt/KDE bridge supports 64 controls per process and 511 UTF-16 code units per control.
