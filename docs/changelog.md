# Changelog / Nơi đã sửa

Mỗi mục là một thay đổi đã kiểm tra (build sạch + test/boot khi có thể).
Định dạng: ngày, phạm vi, mô tả, chứng cứ.

## 2026-12-21

### desktop: keep only XFCE
- `Makefile`, `user/screen/Makefile`, `tools/disk.py`, `tools/smoke.py`, `tools/pack.py`, `host/main.c`, `host/session.c`, `host/sf.h`, `user/init.c`, `user/sf-desktop/`
- Xóa nhánh Plasma (`DESKTOP=plasma`, `user/sf-desktop/plasma`, `upstream/` KDE, `tools/plasma_image.py`) và nhánh native `sfscreen` (`DESKTOP=native`, `user/sf-desktop/native`, `/.sfgui` trong boot archive). `DESKTOP` chỉ còn `xfce` (mặc định) và `none`.
- `sfrun` giữ tùy chọn `--vnc` (nay mở phiên XFCE qua `xstart`) và bỏ `--plasma`; `SF_START_PLASMA` không còn.
- Chứng cứ: `flock /tmp/opencode/sf-build.lock make -j2` dựng `build/sfos/boot.img` với XFCE.

## 2026-12-20

### runtime: Task Manager opens a populated window
- `runtime/windialog.c`, `runtime/winlist.c`, `runtime/controls.c`, `runtime/controls.h`, `runtime/user32.c`
- Cửa sổ taskmgr được tạo nhưng trông trống vì 4 lỗi: template dialog `MENU` bị bỏ qua; dialog `WS_CHILD|DS_CONTROL` không được nhúng làm trang; `TCM_SETCURFOCUS` không gửi `TCN_SELCHANGE`; `SetWindowPos`/`MoveWindow`/`GetWindowRect`/`ShowWindow` từ chối vị trí/handle của trang.
- Chứng cứ: ảnh /tmp/opencode/tm5/taskmgr-window.png – menu bar, tab strip, bảng Task/Status và các nút hiển thị đúng. Danh sách task còn trống vì API liệt kê tiến trình mới được stub.

### runtime: complete the DLL imports of the shipped Windows apps
- `runtime/*.c`, `*.def`, `runtime/modules.txt`, `Makefile`
- Rà import của các exe trong `build/wine/apps` so với export runtime (`tools/winapi.py --check`) và thêm các hàm thiếu: gdi32 (Rectangle, Ellipse, TextOutW, StartDocW/EndDoc/StartPage/EndPage, EnumFontFamiliesExW, region/clip...), user32 (capture/focus, scroll, window placement, hooks, accelerator, MDI, dialog helpers...), shlwapi (StrCmpNW, PathRemoveExtensionW, StrRetTo...), comctl32 (ImageList, CreateToolbarEx, subclass, DSA), shell32 (DragQueryFileW, SHGetFolderPathW, IL* ordinals), kernel32 (atoms, GetPrivateProfileStringW), winlocale (FormatMessageA...), advapi32 (RegDeleteKeyExW, IsTextUnicode), ole32 (CoGetMalloc, CLSIDFromString), winextra, và các DLL mới `comdlg32.c`, `version.c`, `mpr.c`.
- Chứng cứ: build sạch; boot smoke chạy cả 5 app, không còn dòng `[pe] unresolved` nào cho taskmgr, winefile, explorer, regedit, notepad.

### host: sfrun --help matches the options
- `host/main.c`
- `-b`, `-w`, `-0` hoạt động nhưng chỉ nằm gộp một dòng với `--backend`; nay mỗi option có dòng mô tả. `--backend` ghi đúng `sigsys|native` (mặc định là ptrace khi không truyền flag; truyền `ptrace` bị từ chối).
- Chứng cứ: `flock … make -j2 sfrun` sạch với `-Werror`; `./sfrun --help` exit 0, `--backend ptrace` exit 2.

### aarch64: build and boot the ARM64 kernel
- `kernel/sfpkg.c`
- `descriptor`/`descriptor_size` chỉ dùng trong `#ifndef __aarch64__`; đưa khai báo vào cùng điều kiện để `-Werror=unused-variable` không chặn build ARM.
- Chứng cứ: `make -j2 arm64-image` OK → `build/aarch64/app.elf`; boot QEMU virt tới `sfsh$` (serial /tmp/opencode/arm64/serial.log); x86_64 `build/kernel.bin` vẫn OK.

### kernel: raise MAX_TASK and keep file_read scratch off the stack
- `include/kernel.h` (`MAX_TASK 64→256`), `kernel/vfs.c` (`file_read`)
- Một phiên XFCE bình thường đã dùng ~50 task; thread của mỗi GTK app cộng loader glycin làm tràn 64 slot nên `clone` trả `EAGAIN` và glycin panic ("cannot spawn async-io thread").
- Buffer sinh văn bản `/proc`/`/sys` (kích thước `MAX_TASK*(PATH_MAX+16)`, lớn hơn nữa khi tăng MAX_TASK) được cấp phát bằng `kmalloc` thay vì để trên kernel stack 128 KiB.
- Chứng cứ: sau sửa, `folder.svg: 120x128 ok`, `application-x-generic.png: 16x16 ok`, panel/xfwm4/xfdesktop sống, 0 libwnck assertion; ảnh /tmp/opencode/icon-png/accept-desktop.png.

### kernel: prctl PDEATHSIG, statx on special fds, memfd seals, SCM_RIGHTS sockets
- `kernel/linux.c`, `kernel/task.c`, `kernel/exec.c`, `kernel/net.c`, `kernel/memfd.c`, `include/kernel.h`
- `PR_SET/GET_PDEATHSIG` (prctl 1/2) trước đây trả `-EINVAL`, làm `pre_exec` của Rust `Command::spawn` thất bại nên glycin loader không spawn. Thêm bảng phụ 64 slot `{tid, sig}`, gửi signal khi cha chết, xoá khi exec/reap.
- `statx(AT_EMPTY_PATH)` chấp nhận memfd/pipe/socket như `stat_fd` (memmap2 `fstat` trên memfd cần điều này).
- memfd seal đúng theo Linux (`SEAL=1, SHRINK=2, GROW=4, WRITE=8, FUTURE_WRITE=16`), tôn trọng seal khi resize/write, nhớ `MFD_ALLOW_SEALING`; `F_ADD_SEALS/F_GET_SEALS` trên memfd.
- `sendmsg` SCM_RIGHTS cho phép gửi `SOCK_OBJ` (glycin chuyển D-Bus socket cho loader).
- Chứng cứ: trước – panel abort `libwnck xutils.c:1510` + "Bad file descriptor"; sau – icon load OK, `grep -c Wnck serial.log` = 0, `pdeath`/`fdpass` probe trong guest đúng, ảnh /tmp/opencode/gly-dbus/g2.png, f2.png.

### kernel: display owner is the controlling tty, not the foreground group
- `kernel/tty.c` (`tty_ioctl`, `SF_DISPLAY_OPEN`)
- Linux chỉ kiểm controlling terminal khi mở `/dev/tty`; foreground process group điều khiển SIGTTIN/SIGTTOU trên read/write, không phải open/ioctl. Vì vậy `xstart &` (job ở process group riêng) trước đây bị `sf-display: mode: Permission denied` và session kết thúc.
- `display_ioctl` vẫn giữ một owner mỗi tty; các ioctl sau `OPEN` vẫn cần fd `/dev/tty` của owner (nên input không mất kiểm soát).
- Chứng cứ: trước – "mode: Permission denied" + session ended; sau – `[sf-display] X11 1280x800`, desktop sống >160 s khi chạy nền; foreground `xstart` vẫn OK (150 s). Ảnh trong /tmp/opencode/tty-fg/.

### kernel: vfork / CLONE_VFORK
- `include/kernel.h`, `kernel/task.c`, `kernel/exec.c`
- Rust `Command::spawn` dùng `posix_spawn` = `clone(CLONE_VM|CLONE_VFORK)`. Thêm ngữ nghĩa vfork: parent ngủ `WAIT_CHILD`, child exec xong thì đánh thức parent với tid, exec lỗi thì đánh thức với lỗi.
- Chứng cứ: `spawntest`, `forktest`, `pairtest` trong guest đều chạy đúng; `glycin-svg` cuối cùng đã được exec.

### kernel: tty ioctl
- `kernel/tty.c`
- `TIOCGPGRP` (0x540f và 0x40087468) trả foreground process group thay vì `-ENOTTY`.
- Chứng cứ: build sạch.

### kernel: ioctl fd validation
- `kernel/linux.c`
- ioctl trên fd không tồn tại trả `-EBADF` thay vì `-ENOTTY` (giống Linux).
- Sửa out-of-bounds: kiểm tra biên `(unsigned)a<MAX_FD` nhưng index `slot[a]` bằng fd 64-bit; giờ index bằng `(unsigned)a`. Tìm thấy bằng syscall fuzzing (`a=0x2000000000` gây panic).
- Chứng cứ: fuzzer 5653 lệnh / 333 syscall không còn panic sau khi sửa.

### runtime: advapi32 registry exports
- `runtime/advapi32.c`
- Thêm `RegQueryValueW/A` và `RegSetValueW/A` (legacy API đọc/ghi default value). winefile import `RegQueryValueW` nên trước đây PE loader dừng với "Exec format error".
- Chứng cứ: build sạch.

### docs
- `README.md`, `README.vi.md`, `docs/desktop.md`, `docs/network.md`, `docs/policy.md`: cập nhật theo `run.sh`/Makefile hiện tại, số DLL x64 (34).
- `docs/man/`: `sfos.1`, `sfos.conf.5`, `sfrun.1`, `xstart.1` (sửa roff bug làm mất ví dụ, `--backend`, `sf.exe`, `.sfbdl cmdline`, `/.sfbin` PATH).
- `docs/architecture.md`, `docs/architecture.vi.md`: đối chiếu code, sửa sơ đồ boot, đường dẫn DOS, entry `trap`, `sfscreen`...
- `docs/phone.md`, `docs/phone.vi.md`: năm thành phần của OS điện thoại, mức hoàn thiện thực tế (chưa có modem/touch/UI cảm ứng).
- `docs/sfkg.md`: định dạng `.sfkg`/`.sfbdl` (container có index, header 64 byte, member 48 byte, CRC-32).

### tools: sfpkg
- `tools/sfpkg.py`: pack/list/unpack/verify/selftest cho `.sfkg`/`.sfbdl`; `build()` từ chối tên member trùng; selftest roundtrip byte-for-byte và phát hiện hỏng CRC.
- Chứng cứ: `python3 tools/sfpkg.py selftest` OK, roundtrip test OK.
