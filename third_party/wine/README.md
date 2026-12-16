# Wine source in SF

The x86-64 runtime includes selected implementations from [Wine 11.0](https://github.com/wine-mirror/wine/tree/db11d0fe6a169c457e23d007e20404643d067aa8/dlls) under [LGPL-2.1-or-later](COPYING.LIB). The files retain their original copyright notices. `import.py` records the source paths and ranges, replaces Wine's internal includes and adds export attributes. `port.h` supplies the MinGW declarations and small local helpers for freestanding builds.

| SF DLL | Wine implementation |
| --- | --- |
| `shell32` | `shcore/main.c` command line parsing in `argv.c` |
| `ntdll` | `rtlbitmap.c` bitmaps and runs |
| `kernelbase` | `path.c` PathCch operations |
| `crypt32` | `base64.c` binary, Base64 and hex conversion |
| `user32` | `uitools.c` rectangles, `wsprintf.c` formatting, `lstr.c` OEM conversions and `msgbox.c` entry points |

`programs/` contains selected Wine applications; `dlls/` contains the Control Panel modules. Both retain their upstream source files, resources and copyright notices under the terms in `COPYING.LIB`. `tools/wine_apps.py` verifies and extracts the pinned Wine archive, overlays these checked-in files, then builds and installs the selected EXE/CPL targets. Reproduce the build with `make wine-apps WINE_BUILD=/path/to/build`. `DESKTOP=plasma` images include these targets automatically when Windows support is enabled; other profiles can select them through `WIN_APPS`. Use `python3 tools/wine_apps.py /path/to/build --list` to list the expected outputs.

SF loads PE files and handles NT calls. `MessageBoxIndirect` and child controls use [SF USER32](../../runtime/user32.c) and the Plasma display owner. No Wine server or Wine desktop is required.

To reproduce the import, use a local Wine checkout containing the pinned commit. The build uses the checked-in C files directly.

```sh
python3 third_party/wine/import.py /path/to/wine
make -j4 winapi
```

Rebuild or replace individual DLLs in `build/root/Windows/System32/` before packing an image. The archive includes `/Windows/COPYING.LIB`. `WINDOWS=off` omits this runtime.
