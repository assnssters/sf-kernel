# SF desktop

Run `make -j8 shell-gui` or `make -j8 sfos-gui` on an x86-64 Linux host with a graphical session. In the QEMU window, type `xstart` at the Bash prompt. `./run.sh gui` and `SF_GUI=1 ./run.sh sfos` open prebuilt images. Use `make test-screen` on a headless machine.

For Debian or Ubuntu, install these desktop dependencies in addition to the kernel build tools.

```sh
sudo apt-get install libwayland-dev libwayland-bin wayland-protocols libxcb1-dev \
    libxkbcommon0 xkb-data python3-pil fonts-dejavu-core x11-utils wayland-utils
```

Install `qemu-system-gui` for an interactive QEMU window. The automated tests use a virtual display and QMP.

![QEMU running three clients after moving Notes and typing hello](desktop.png)

The default session starts three independent processes. Clock uses libxcb to send images to X11. Click it to change the hour format. Memory reads `/proc/meminfo` every second and sends an XRGB buffer through Wayland. Notes is a MinGW PE32+ application using a USER32 message loop. Its text lives until you close it.

| Action | Input |
| --- | --- |
| Move or focus a window | Drag its title bar or click the window |
| Start or raise one of the three applications | Click its dock button |
| Cycle through windows, including minimized ones | Alt+Tab |
| Maximize or restore | Alt+Enter or the square button |
| Minimize | Alt+M or the dash button |
| Ask the focused client to close | Alt+F4 or the cross button |
| Switch text consoles while keeping the desktop alive | Ctrl+Alt+F1 through F4 |
| End the desktop session and return to Bash | Esc |

`xstart --empty` opens the desktop with the dock. `xstart PROGRAM [ARGS...]` launches a specific program, for example `xstart notes.exe`, `xstart sf-xwininfo -root` or `xstart sf-wayland-info`. The latter two commands use the distribution's `xwininfo` and `wayland-info` with the bundled loader. Another console can connect using `DISPLAY=:0`, `XDG_RUNTIME_DIR=/tmp` and `WAYLAND_DISPLAY=wayland-0`. Win32 windows belong to the launching tty. Only one tty can own the display at a time.

## Implementation and limits

The [compositor](../user/screen/) runs in user space on the QEMU PC. The foreground process claims the console, switches the VGA adapter to 1024×768 and sends frames through the [display ioctls](../include/screen.h). PS/2 keyboard and relative mouse events follow the active console. The kernel restores the 640×480 console when the display owner closes, exits or executes a new program. Window decorations share a [WinUI-inspired title bar](../third_party/winui/). Build-time rasterization uses DejaVu Sans and the host XKB default layout. See `/.sfgui/NOTICES` in the image.

- The X11 endpoint supports little-endian local streams, one TrueColor top-level window per connection, simple graphics contexts, fills, ZPixmap uploads, exposure, keyboard, pointer and close events. Extensions and full Xlib or toolkit support are incomplete.
- Wayland uses libwayland-server, `wl_compositor` v1, `wl_shm`, `xdg_wm_base` v1, an output and a seat. Top-level XRGB8888 and ARGB8888 buffers up to 1024×768 are displayed opaque. Maximizing scales a client buffer. Popups, hardware acceleration and clipboard protocols are unavailable.
- Win32 supports text windows, message boxes and a subset of USER32 events. Desktop text rendering currently covers printable ASCII. Full GDI composition, native WinUI applications and Direct3D are outside this implementation.
- These local display sockets serve one trusted, single-user guest. The desktop uses the guest's Unix stream namespace and has no remote listener or Xauthority authentication.

`make test-screen-sfos SFOS_FS=/path/to/sfos.ext4` repeats the QMP checks on a temporary copy of SFOS, then runs `e2fsck -fn`. The scripts write `build/screen*.png` and `build/screen*.log`.
