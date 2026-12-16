# Ứng dụng Wine trên SF Kernel

[English](windows.md)

`make wine-apps` biên dịch 31 EXE và bốn CPL từ Wine 11.0 tại commit `db11d0fe6a169c457e23d007e20404643d067aa8`. Mã nguồn và tài nguyên nằm trong `third_party/wine/programs` và `third_party/wine/dlls`, giữ thông báo bản quyền upstream và giấy phép LGPL. `DESKTOP=plasma WINDOWS=win64` hoặc `WINDOWS=wow64` đưa các tệp vào gói khởi động và thêm mục EXE vào Kickoff. `WINDOWS=off` bỏ chúng.

Các chương trình này dùng trình nạp PE và DLL WinAPI của SF. Phiên Linux host chạy bằng `sfrun --wine` dùng bundle Wine riêng; kết quả của bundle đó không xác nhận mức tương thích của SF Kernel.

Trình nạp PE đổi tên chương trình dùng đường dẫn Unix tuyệt đối sang đường dẫn DOS trong tham số khởi động và dòng lệnh Windows. Wine CMD nhờ đó đọc đúng `/c` khi Bash hoặc Plasma gọi `/Windows/Apps/cmd.exe`. Snapshot QEMU x86-64 đã qua probe ranh giới CRT và lệnh `for /f` UTF-16 lồng nhau sau bản sửa; shell Linux ARM64 cũng đã khởi động và thoát sạch.

Audit hiện khớp **2199/2642 import tĩnh** và **97/163 import nạp trễ**. Trong 35 mục, 26 đủ import tĩnh và 23 đủ cả import tĩnh lẫn nạp trễ. Khớp tên hàm chưa xác nhận hành vi đúng. Để chạy lại sau khi biên dịch runtime và ứng dụng:

```sh
make -j4 winapi wine-apps
python3 tools/winapi.py --delay --check build/wine/apps/*.exe build/wine/apps/*.cpl
```

Audit hiện trả mã 1 vì vẫn thiếu import. Bảng chỉ ghi hành vi đã được chạy kiểm chứng. Dấu gạch ngang nghĩa là không tìm thấy import nạp trễ.

| Tệp | Import tĩnh | Import nạp trễ | Hành vi đã thử trong guest SF |
| --- | --- | --- | --- |
| `attrib.exe` | 40/40 | — | Thuộc tính tệp |
| `cmd.exe` | 183/183 | — | Chuyển hướng, pipe, `for /f` ANSI/UTF-16, `mklink` |
| `control.exe` | 15/15 | — | Mở CPL |
| `dxdiag.exe` | 50/50 | — | Chỉ audit import |
| `explorer.exe` | 125/182 | 15/36 | Thiếu import; chưa xác nhận |
| `fc.exe` | 45/45 | — | So sánh tệp |
| `find.exe` | 41/41 | — | Tìm văn bản |
| `findstr.exe` | 41/41 | — | Tìm văn bản |
| `hostname.exe` | 20/20 | 1/1 | Tên máy guest |
| `ipconfig.exe` | 28/28 | — | Thông tin adapter/DHCP/IP |
| `msiexec.exe` | 67/80 | — | Thiếu runtime MSI; chưa xác nhận |
| `netstat.exe` | 45/45 | — | Thông tin kết nối |
| `notepad.exe` | 80/127 | — | Thiếu import; chưa xác nhận |
| `ping.exe` | 38/38 | — | Loopback và timeout tới `192.0.2.1` |
| `reg.exe` | 74/74 | 1/1 | Chỉ audit import |
| `regedit.exe` | 95/95 | 66/109 | Xuất Registry bằng `/e`; chưa xác nhận GUI |
| `sc.exe` | 40/40 | — | Chỉ in hướng dẫn |
| `sort.exe` | 51/51 | — | Sắp xếp đầu vào |
| `systeminfo.exe` | 45/45 | — | WMI cục bộ chỉ đọc: OS/CPU/RAM/mạng |
| `taskkill.exe` | 48/48 | — | Chỉ in hướng dẫn |
| `tasklist.exe` | 47/47 | — | Danh sách tiến trình |
| `taskmgr.exe` | 105/172 | — | Thiếu import; chưa xác nhận |
| `timeout.exe` | 20/20 | — | Chờ trong console |
| `uninstaller.exe` | 56/56 | 5/6 | Thiếu import nạp trễ; chưa xác nhận |
| `where.exe` | 39/39 | — | Tìm chương trình |
| `whoami.exe` | 42/42 | — | Người dùng guest |
| `winecfg.exe` | 134/204 | — | Thiếu import; chưa xác nhận |
| `winefile.exe` | 111/186 | — | Thiếu import; chưa xác nhận |
| `winver.exe` | 14/14 | — | Cần thử tiếp focus và hiển thị cửa sổ |
| `wordpad.exe` | 122/187 | — | Thiếu import; chưa xác nhận |
| `xcopy.exe` | 73/73 | — | Sao chép tệp |
| `appwiz.cpl` | 87/87 | 0/1 | Hộp thoại Qt/KDE; chưa cài được MSI |
| `desk.cpl` | 49/65 | — | Thiếu import; chưa xác nhận |
| `inetcpl.cpl` | 61/61 | 9/9 | Bốn trang, Apply/Cancel, mở lại thiết lập WPAD |
| `joy.cpl` | 68/101 | — | Thiếu import; chưa xác nhận |

Kiểm thử CRT bao gồm CRLF đúng ranh giới bộ đệm đầu ra, CR lặp, CR cuối tệp, BOM và surrogate UTF-16, đọc binary, EOF, seek/tell, `_wpopen` đọc/ghi và mã thoát tiến trình con. Các probe nằm ngoài cây mã nguồn.

Ảnh SFOS ghi được riêng đã qua trao đổi TCP WinSock với listener trên host. Policy enforce chặn tạo socket của executable bị hạn chế bằng `WSAEACCES`. Proxy server, danh sách bypass, URL PAC và cờ WPAD được ghi qua `InternetSetOptionW` đã đọc lại đúng qua `InternetQueryOptionW` sau khi tắt máy và boot QEMU lần hai. Kết quả này xác nhận cấu hình được lưu; chưa thử thực thi PAC hay phát hiện WPAD.

Kiểm tra GUI chặt hơn yêu cầu desktop và panel được map, wallpaper có hình và cửa sổ ứng dụng biến mất sau khi tiến trình thoát. Guest SF đã vẽ wallpaper nhưng chưa qua kiểm tra panel sẵn sàng. Một lần truy vết 600 giây thấy các applet tiếp tục khởi tạo tới đồng hồ và nút show-desktop; lần chạy 900 giây bằng `xstart` production vẫn để cửa sổ panel chưa map (`map=0`, `1280x62+0+738`). Việc giải phóng heap đã đổi từ quét toàn bộ vùng cấp phát sang xử lý theo các block trống kề nhau, nhưng lần chạy dài hơn chưa chứng minh heap là nguyên nhân. Cùng ảnh đã stage map được cả desktop và panel khi chạy bằng `sfrun` trên Linux host; đối chiếu này chưa xác nhận đường hiển thị của SF. Các kiểm tra API và focus trước đó chưa đủ để xác nhận Plasma hiển thị đầy đủ.

`appwiz.cpl` vẫn thiếu `msi.dll!MsiInstallProductW`. Quản lý chứng chỉ trả `ERROR_NOT_SUPPORTED`; xóa URL cache chưa quản lý cache lưu lâu dài. Hủy hộp chọn tệp, điều khiển dịch vụ, dừng tiến trình, âm thanh và USB cần thêm kiểm thử hành vi. Cầu nối Qt/KDE hỗ trợ 64 điều khiển mỗi tiến trình và 511 đơn vị mã UTF-16 mỗi điều khiển.
