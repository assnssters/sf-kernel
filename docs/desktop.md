# SF desktop

SF runs the **XFCE4** desktop on the x86-64 QEMU guest. XFCE supplies the window manager, panel, desktop, application finder, settings dialogs and terminal, and an `sf-display` bridge presents the X11 framebuffer on SF video and forwards keyboard and mouse input. Win32 windows appear as X11 windows under the XFCE window manager.

For Debian or Ubuntu, install these desktop dependencies in addition to the kernel build tools.

```sh
sudo apt-get install libx11-dev libxext-dev libxdamage-dev libxtst-dev \
    xvfb x11-utils python3-pil patchelf git
xargs sudo apt-get install -y --no-install-recommends < user/sf-desktop/xfce/ubuntu-26.04.txt
git submodule update --init --depth 1 -- user/sf-desktop
```

Install `qemu-system-gui` for an interactive QEMU window. The kernel pins [SF Desktop](https://github.com/assnssters/sf-desktop) as a submodule.

## XFCE on SFOS

Use an Ubuntu 26.04 x86-64 host with the [kernel build tools](../README.md#build-and-boot) and [SFOS 1.1](../README.md#sfos-and-xfce). From the kernel checkout, build the guest. XFCE is the default desktop.

```sh
make -j4 xfce-image SFOS_FS=/path/to/sfos-v1.1.0-amd64.ext4.gz
make xfce-gui
```

At `sfos#`, run `xstart` and wait for the panel and desktop. The guest has 2304 MiB of RAM. The default resolution is 1280×800 at 96 DPI. Use `xstart --resolution 1600x900` to change it for one session.

- Open applications from the panel or the application menu.
- **Alt+F4** closes the active window and **Alt+Tab** changes focus.
- **Alt+Esc** returns to Bash. Use `exit` on tty1 to flush the volume and power off.

The [image builder](../tools/xfce_image.py) takes a compressed SFOS image or a stopped `.ext4` volume with your packages and files. It estimates the extra space from the staged XFCE files, leaves ext4 working room and runs `e2fsck` before and after installation. XFCE uses a private loader and libraries in `/opt/xfce`. Existing X11 and D-Bus files on the volume take precedence. Subsequent boots reuse `state/xfce/rootfs.ext4`. To install a rebuilt runtime, choose a fresh `XFCE_DIR` for both `xfce-image` and `xfce-gui`.

XFCE uses Xvfb, a D-Bus session bus, `xfwm4`, `xfce4-panel` and `xfdesktop`. `sf-display` copies the shared XWD framebuffer to SF video, forwards input with XTest and presents Win32 surfaces as X11 windows. GPU compositing and desktop portals are unavailable.

For a [single raw disk](../README.md#raw-disk-and-usb), use `make raw DESKTOP=xfce SFOS_FS=/path/to/sfos.ext4.gz`. Start the resulting image with `make raw-usb DESKTOP=xfce SF_GUI=1` or `make raw-run DESKTOP=xfce SF_GUI=1`. Both use the writable filesystem on the same medium.

## Display and terminals

`xstart` accepts `--resolution WxH`. The session opens Xvfb at that size, then `sf-display` maps its XWD framebuffer file, validates the header, sets the SF video mode through the display ioctls and flips damaged pixels. QEMU VBE supports outputs from 800×600 through 1920×1080 with widths divisible by eight.

XFCE's terminal has its own `/dev/pts/N`, Bash history and foreground job. Ctrl+C interrupts the focused job and `exit` closes one shell. The font covers printable ASCII and precomposed Vietnamese characters.

## Windows applications

Use `make xfce-gui WIN_APPS='/path/to/program.exe /path/to/plugin.dll'` and run `/Windows/Apps/program.exe` in Terminal. You can also pass `WIN_APPS` when building a raw image. The [Windows runtime](../runtime/) loads the selected modules and any private libraries you supply. See [running Windows programs](../README.md#run-windows-programs) for command-line use and import checks.

[USER32](../runtime/controls.c) keeps handles and callbacks in the application. The display owner exchanges UTF-16 values, state and notifications with the kernel. Controls are identified by generation and slot so delayed events cannot target a replacement control. Single-line edits report `EN_CHANGE` and buttons report `BN_CLICKED` through `WM_COMMAND`.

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

## Implementation and limits

The [XFCE session](https://github.com/assnssters/sf-desktop/tree/main/xfce) runs in user space on the QEMU PC. The foreground process claims the console, requests a VBE mode and receives frames through the [display ioctls](../include/screen.h). PS/2 keyboard and relative mouse events follow the active console. The kernel restores the 640×480 console when the display owner closes, exits or executes a new program.

- The session is a single-user X11 environment with Qt and GTK software rendering. GPU compositing, a Wayland desktop session and desktop portals are unavailable.
- These local display sockets serve one trusted, single-user guest. The desktop uses the guest's Unix stream namespace and has no remote listener or Xauthority authentication.
