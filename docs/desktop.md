# SF desktop

Choose [KDE Plasma on SFOS](#kde-plasma-on-sfos) for KDE's X11 desktop or the [native desktop](#native-desktop) for the small Bash image and the Wayland Memory client. Both sessions run inside the x86-64 QEMU guest and can display Win32 windows.

For Debian or Ubuntu, install these desktop dependencies in addition to the kernel build tools.

```sh
sudo apt-get install libwayland-dev libwayland-bin wayland-protocols libxcb1-dev \
    libxkbcommon0 xkb-data python3-pil git x11-utils wayland-utils \
    x11proto-dev libvterm-dev fonts-dejavu-mono ncurses-base
git submodule update --init --depth 1 -- user/sf-desktop
```

Install `qemu-system-gui` for an interactive QEMU window. The automated tests use a virtual display and QMP. The kernel pins [SF Desktop](https://github.com/assnssters/sf-desktop) as a submodule.

## KDE Plasma on SFOS

Use an Ubuntu 26.04 x86-64 host with the [kernel build tools](../README.md#build-and-boot) and [SFOS 1.1](../README.md#sfos-and-winmng). From the kernel checkout, install the additional KDE dependencies and build the guest.

```sh
git submodule update --init --depth 1 -- user/sf-desktop
xargs sudo apt-get install -y --no-install-recommends < user/sf-desktop/plasma/ubuntu-26.04.txt
make -j4 plasma-image SFOS_FS=/path/to/sfos-v1.1.0-amd64.ext4.gz
make plasma-gui
```

At `sfos#`, run `xstart` and wait for the floating panel. The first launch can take several minutes under QEMU TCG. The guest has 2304 MiB of RAM. The default resolution is 1280×800 at 96 DPI. Use `xstart --resolution 1600x900` to change it for one session.

![Kickoff with the SFOS favorites on KDE Plasma](plasma-kickoff.png)

- Click **Kickoff**, type `calc` and press Enter. Type `6*7` and press Enter to check the result. **Alt+F4** closes the window.
- Click **Terminal** on the panel and run `stty size` before and after maximizing the window. The default grid changes from 18×80 to 35×138. If you installed `x11-apps` with APT, run `xclock &` to open Ubuntu's X11 clock.
- Open **Notes**, type a line and press **Ctrl+S**. Click its active task to minimize it and click again to restore it. **Alt+Tab** changes focus. Read the saved file with `cat /root/Documents/Notes.txt`.
- **Alt+Esc** returns to Bash. Use `exit` on tty1 to flush the volume and power off. Use `/.sfgui/xstart` at the text console to run the native session on the same volume.

`make plasma` fetches the pinned KDE 6.6.7 `plasma-desktop` and `plasma-workspace` sources. The build changes the default favorites and pinned applications in a working copy, then compiles `plasmashell`, the panel, Kickoff, task manager, Show Desktop and digital clock. The [Plasma build guide](https://github.com/assnssters/sf-desktop/blob/main/docs/plasma.md) lists the Ubuntu libraries, KWin X11 and Breeze versions used with this build.

The [image builder](../tools/plasma_image.py) takes a compressed SFOS image or a stopped `.ext4` volume with your packages and files. It expands a copy by 768 MiB and runs `e2fsck` before and after installation. KDE uses a private loader and libraries in `/opt/plasma`. Existing X11 and D-Bus resources on the volume take precedence. Subsequent boots reuse `state/plasma/rootfs.ext4`. To install a rebuilt runtime, choose a fresh `PLASMA_DIR` for both `plasma-image` and `plasma-gui`.

Plasma uses Xvfb, a D-Bus session, Activity Manager and `kwin_x11`. Qt Quick renders in software. `sf-display` copies the shared XWD framebuffer to SF video, forwards input with XTest and presents Win32 surfaces as X11 windows. KWin handles focus, placement and window frames. GPU compositing, Plasma Wayland, desktop portals and the system session manager are unavailable.

For a headless check, run `make test-plasma PLASMA_DIR=build/plasma-test SFOS_FS=/path/to/sfos.ext4.gz` with a fresh home directory. The [test](../tools/plasma_test.py) uses a snapshot, sends PS/2 input, checks VGA pixels, reads back the note and Terminal size, starts another session and shuts down. See `build/plasma.log` and `build/plasma-*.png`.

## Native desktop

Run `make -j8 shell-gui` or `make -j8 sfos-gui` on an x86-64 Linux host with a graphical session. In the QEMU window, type `xstart` at the Bash prompt. `./run.sh gui` and `SF_GUI=1 ./run.sh sfos` open prebuilt images. Use `make test-screen` on a headless machine. To develop against another copy, set `DESKTOP_SRC=/path/to/sf-desktop/native`. The rest of this guide describes the native session.

![QEMU running SFOS after moving Notes and saving a document](desktop.png)

The default session starts three independent processes. Clock uses libxcb to send images to X11. Click it to change the hour format. Memory reads `/proc/meminfo` and sends a graph through Wayland. Notes uses a USER32 message loop and paints its own client area with GDI. **Save** or **Ctrl+S** replaces `C:\Users\root\Documents\Notes.txt` on SFOS. The standalone Bash image uses `Z:\tmp\Notes.txt` until shutdown. Notes accepts printable ASCII and line breaks up to 4 KiB. Closing discards unsaved edits.

Open **Applications** with the panel button or **Alt+Space**. Browse Utilities, System and Windows or start typing to search all groups. Search for `files` to browse directories. Click a folder to enter it or a file to inspect its size and mode. Use Backspace for the parent directory and F5 to refresh. The network indicator shows the guest's `sf0` IPv4 address. The clock opens a UTC calendar with a 12/24-hour toggle.

![SF Desktop application menu](launcher.png)

## Display and appearance

Open **Settings** on the desktop or search for `display`. Use the + and − buttons to adjust resolution and scale. Select Nuvole, Mountain or Coast for the wallpaper. Click **Effects** to toggle shadows, panel translucency, launcher animation and icon motion. **Apply** or Enter changes the output and saves the settings to `/root/.sf-display` on SFOS or `/tmp/.sf-display` on the offline image. To override saved values for one session, put options before the program name.

```sh
xstart --resolution 1280x800 --scale 125
xstart --resolution 1920x1080 --scale 150 --no-effects terminal
```

The default is 1024×768 at 100%. QEMU VBE supports outputs from 800×600 through 1920×1080 with widths divisible by eight. Scaling ranges from 100% through 200% in steps of 25 percentage points. Choose a resolution that leaves at least 800×540 logical pixels. At 1280×800 and 125%, X11 and Wayland report 1024×640. The compositor scales pointer movement and the completed frame. Screen capture uses the physical resolution.

## Windows applications

Choose **Windows** in the launcher. **Task Manager** shows memory usage and a process snapshot. Click **Reload** to update it. **Explorer** browses the `C:` and `Z:` drives. **Registry Editor** browses HKCU and HKLM. Enter `name=value` to store a string until reboot. **Calculator** accepts two integers and one operator. Click a running application's panel icon to minimize or restore it.

Use `xstart notepad.exe Z:/root/Documents/example.txt` on SFOS to open a specific text file in Notes. To start an interactive `cmd.exe`, click the **cmd.exe** desktop shortcut or run `xstart terminal --cmd`. It gets its own PTY and accepts the [Windows commands](../README.md#windows-commands-and-wow64).

![Task Manager showing Linux and Windows processes on SFOS](taskmgr.png)

## Terminal

Start with `xstart terminal` or choose **Applications → Terminal**. Press **Ctrl+Alt+T** for another Bash window. Type `tty` in both windows to see the two `/dev/pts/N` devices. Start `cat` in each, press Ctrl+C in one, and the other keeps reading. `exit` closes one window. Alt+Esc closes the desktop and returns to the text console.

![Bash on two PTYs, one running a Windows console program](terminals.png)

Terminal uses libvterm, DejaVu Sans Mono and `TERM=xterm-256color`. Bash starts with `--noprofile --norc -i` and keeps history in memory. At the default resolution and scale, the grid changes from 80 columns by 18 rows to 107 by 30 on maximize. `TIOCSWINSZ` updates the PTY and signals the foreground group with `SIGWINCH`. The font covers printable ASCII and precomposed Vietnamese characters. The client has no scrollback or clipboard support.

### Windows console handles

On x86-64 a PE program started from Bash can open `CONIN$` and `CONOUT$` with `CreateFileA/W`. Both names resolve through `/dev/tty` in the calling session. `CON` and `\Device\Console` also use the controlling terminal. Redirecting stdout to a file leaves `CONOUT$` available for interactive messages. Use `WriteFile` for the redirected stream and `WriteConsoleA/W` for the console.

| Operation | Required access |
| --- | --- |
| `ReadConsoleA/W` | Read access on the input handle |
| `WriteConsoleA/W` | Write access on the output handle |
| `GetConsoleMode` and `SetConsoleMode` | Read access on the selected handle |
| `GetConsoleScreenBufferInfo` | Read access on the output handle |
| `FlushConsoleInputBuffer` | Write access on the input handle |
| Wait for input to become readable | `SYNCHRONIZE` on the input handle |

The input mode controls line editing, echo and processed Ctrl+C. Echo requires line mode. The graphical PTY accepts `ENABLE_VIRTUAL_TERMINAL_PROCESSING` on output. Handles for the same terminal share mode changes. Duplicates and inherited handles keep their direction even when a child uses a different standard stream for them.

With processed input enabled, Ctrl+C invokes a registered handler on one new thread per foreground Windows process. A blocked synchronous console `ReadFile` completes with zero bytes and `ERROR_OPERATION_ABORTED`. An unrelated wait, such as a thread waiting for an event, continues. Bash waits for the last thread of the process to exit. A service or a child started with `DETACHED_PROCESS` or `CREATE_NO_WINDOW` runs in a separate session without the parent's controlling terminal. An explicit pipe in `STARTUPINFO` still works.

`AttachConsole` accepts `ATTACH_PARENT_PROCESS` or a process ID when the target belongs to the caller's originating session and display VT. It opens the terminal independently of redirected streams, preserves explicit non-null standard handles, and rolls back a failed attachment. `FreeConsole` invalidates console handles and resets control handlers; `GetConsoleProcessList` lists live processes in the same console scope. An already-attached caller receives `ERROR_ACCESS_DENIED`; a target without a console returns `ERROR_INVALID_HANDLE`, and a nonexistent process returns `ERROR_INVALID_PARAMETER`. Detached services have no console scope. Direct paths such as `Z:\dev\pts\N`, `Z:\dev\ttyN`, `Z:\dev\console` and `Z:\dev\ttyS0` enforce the same session and VT checks.

`./run.sh test` connects [Linux PTY masters](../tests/init.c) to [a Windows program](../tests/windows.c). The test round-trips `Việt 🌏` through UTF-16, verifies all 9,000 bytes of a write larger than the PTY queue and checks the resize from 93×27 to 107×30. It also checks reduced access on inherited handles, attachment errors, console process lists, access to the current PTY, rejection of another PTY and VT, a detached child writing to a pipe across Ctrl+C, and a worker receiving Ctrl+C after the main thread has exited. The [WinMNG test](winmng.md#run-winmng-in-sf-desktop) exercises the same path through the graphical keyboard.

## Controls

| Action | Input |
| --- | --- |
| Move or focus a window | Drag its title bar or click the window |
| Find and open an application | Alt+Space, type a name, select with arrows and press Enter |
| Open another Bash window | Ctrl+Alt+T |
| Start, raise or minimize a pinned application | Click its task button |
| Switch desktops or move the focused window | Alt+1 or Alt+2, add Shift to move |
| Hide and restore visible windows on this desktop | Alt+D or the rightmost panel button |
| Cycle through windows, including minimized ones | Alt+Tab or Alt+Shift+Tab |
| Maximize or restore | Alt+Enter or the square button |
| Minimize | Alt+M or the dash button |
| Ask the focused client to close | Alt+F4 or the cross button |
| Switch text consoles while keeping the desktop alive | Ctrl+Alt+F1 through F4 |
| Close a menu or end the session and return to Bash | Esc, or Alt+Esc when Terminal or Command Prompt has focus |

`xstart --empty` opens the desktop with the dock. `xstart PROGRAM [ARGS...]` launches a specific program, for example `xstart notes.exe`, `xstart sf-xwininfo -root` or `xstart sf-wayland-info`. The latter two commands use the distribution's `xwininfo` and `wayland-info` with the bundled loader. Another console can connect using `DISPLAY=:0`, `XDG_RUNTIME_DIR=/tmp` and `WAYLAND_DISPLAY=wayland-0`. Win32 windows belong to the launching tty. Only one tty can own the display at a time.

## Implementation and limits

The [compositor](https://github.com/assnssters/sf-desktop/tree/main/native) runs in user space on the QEMU PC. The foreground process claims the console, requests a VBE mode and sends frames through the [display ioctls](../include/screen.h). PS/2 keyboard and relative mouse events follow the active console. The kernel restores the 640×480 console when the display owner closes, exits or executes a new program. Window decorations share a [WinUI-inspired title bar](../third_party/winui/). The build rasterizes Inter and generates a US XKB layout. See `/.sfgui/NOTICES` in the image.

- The X11 endpoint supports little-endian local streams, one TrueColor top-level window and one depth-24 pixmap per connection, simple graphics contexts, fills, ZPixmap uploads, exposure, `GetKeyboardMapping`, keyboard, pointer and close events. Clock, Files and Terminal redraw on `ConfigureNotify` and present the changed rows of the pixmap with one `CopyArea` request per frame. Extensions and full Xlib or toolkit support are incomplete.
- Wayland uses libwayland-server, `wl_compositor` v1, `wl_shm`, `xdg_wm_base` v1, an output and a seat. Top-level XRGB8888 and ARGB8888 buffers up to 1920×1080 are displayed opaque. Memory acknowledges `xdg_surface.configure` and replaces its shared buffer after release. Popups, hardware acceleration and clipboard protocols are unavailable.
- Win32 supports text windows, message boxes and a subset of USER32 events. `SetDIBitsToDevice` accepts complete 32-bit `BI_RGB` client buffers in either row order. Notes reflows its text on `WM_SIZE` using `GetClientRect`. The compositor requests the latest buffer by serial and revision through `SF_DISPLAY_SURFACE`. Partial updates, native WinUI applications and Direct3D are unsupported.
- These local display sockets serve one trusted, single-user guest. The desktop uses the guest's Unix stream namespace and has no remote listener or Xauthority authentication.

`make test-screen-sfos SFOS_FS=/path/to/sfos.ext4` repeats the QMP checks on a temporary copy of SFOS, reads both saved documents and the display configuration back from disk, then runs `e2fsck -fn`. Both images exercise independent PTYs, Readline edits, Ctrl+C isolation, the Win32 tools, live resizing, scaled pointer input, VT restoration and 1080p output. The scripts write `build/screen*.png` and `build/screen*.log`.
