# Kiểm thử rootfs amd64

Sáu rootfs đạt **24/24 điểm** trong [lần dựng sạch](test.log). Mỗi ô kết quả dẫn tới đầu ra đầy đủ của bốn lệnh trên một rootfs.

| Rootfs | Phiên bản quan sát được | SF trong QEMU | `ENOSYS` trên SF |
| --- | --- | ---: | --- |
| BusyBox tĩnh | BusyBox v1.37.0 | [4/4](qemu-busybox.log) | `rseq` × 3 |
| Alpine 3.21.3 | apk-tools 2.14.6 | [4/4](qemu-alpine.log) | 0 |
| Debian 12 bookworm slim | apt 2.6.2 | [4/4](qemu-debian.log) | `rseq` × 5 |
| Ubuntu Base 24.04.4 LTS | apt 2.8.3 | [4/4](qemu-ubuntu.log) | `rseq` × 5 |
| Arch Linux bootstrap 2026.12.01 | Pacman v7.1.0 | [4/4](qemu-arch.log) | `rseq` × 5 |
| Fedora Linux 43 Container Image | dnf5 5.2.17.0 | [4/4](qemu-fedora.log) | `rseq` × 5 |

## Phương pháp

[Bộ thử](../tools/distros.py) chạy `/bin/sh -c` với `uname -a && cat /etc/os-release && ls /` rồi nối lệnh thứ tư bằng `&&`. Lệnh cuối là `busybox --help`, `apk --version`, `apt --version`, `pacman --version` hoặc `dnf --version` tùy rootfs. BusyBox in phiên bản trên dòng đầu của `--help`. Cây BusyBox tối thiểu do bộ thử tạo, gồm binary tĩnh, các symlink applet, thư mục cơ bản và `/etc/os-release`.

Mỗi lần chạy phải trả mã 0, có `Linux` và `x86_64` trong kết quả `uname`, đúng `ID` của rootfs, có `bin` và `etc` trong danh sách thư mục và có dòng phiên bản. QEMU còn phải ghi nhận PID 1 vào Ring 3 và thoát thành công. Thử nghiệm dừng ở truy vấn phiên bản trình quản lý gói.

```sh
make -s -j8 test-distros
```

- QEMU 10.2.1 chạy TCG, `-cpu max`, một CPU, 384 MiB RAM, virtio-blk và virtio-net. SF trả `Linux sf 6.1.0-sf` qua `uname`. Các ảnh ext4 được lấy từ cache. `OPTIONS=sf.strace=1` ghi từng lần lỗi và tổng số khi PID 1 thoát. Tổng hợp khớp với 23 dòng syscall, tất cả đều là số 334, tức `rseq`.
- [URL và SHA256 của năm archive](../tools/distros.py) được lưu cùng mã nguồn. Fedora dùng layer duy nhất của ảnh OCI, có SHA256 `859b9c41f57c90103c545a62cea9153c7b6b158cb603f844bbca822b5dda1f29`. BusyBox tĩnh từ gói Ubuntu `1:1.37.0-7ubuntu1` ở lần thử này có SHA256 `df12634c17fcdca839ae5dc47d7627b7558511f7645de7c99ccf097a0f28ed5b`.

## Trình nạp thực tế trong QEMU

| Rootfs | Đường dẫn sau khi giải symlink |
| --- | --- |
| BusyBox | Liên kết tĩnh, không có `PT_INTERP` |
| Alpine | `/lib/ld-musl-x86_64.so.1` |
| Debian, Ubuntu | `/usr/lib/x86_64-linux-gnu/ld-linux-x86-64.so.2` |
| Arch | `/usr/lib/ld-linux-x86-64.so.2` |
| Fedora | `/usr/lib64/ld-linux-x86-64.so.2` |

## Mạng trên Alpine

[Bộ thử mạng](network.log) nhận DHCP, phân giải `probe.sf.test` thành `10.0.2.2`, nhận 1/1 gói ICMP và tải đúng nội dung HTTP bằng `wget`.
