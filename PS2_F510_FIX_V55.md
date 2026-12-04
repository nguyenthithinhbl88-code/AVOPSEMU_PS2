# AVOPSEMU PS2 — sửa dừng ở ghi MMIO 0x1000F510

## Phân tích log (avopsemu_ps2_log.txt, v54)

- Dừng sau **15 941 987 lệnh** tại `PC=8000E4B8`: `PS2 unmapped/read-only write @ 0x1000f510`.
- Lệnh gây dừng: `ac400000` = `sw zero,0(v0)` với `v0 = 0x1000F510` (tính từ `3c021000` + `3442f510` ở 8000E4A8..E4B0). Lệnh kế tiếp là `j 0x8000E618`, nên BIOS vẫn đang chạy bình thường và chỉ bị chặn bởi một thanh ghi chưa ánh xạ.
- KPUTCHAR kết thúc ở `# Initialize VU0 ...`, tức là F510 được ghi **ngay trước/trong lúc khởi tạo VU0**. Phần COP2 của log cho thấy đã vượt qua bước FBRST của v50 (214 lượt chuyển COP2, VU1 reset=1).
- BIOS vẫn chưa bật mạch hiển thị GS (`PMODE=0`), IOP chưa chạy, DMA chưa có tag nào.

## Thay đổi

- Ánh xạ **một thanh ghi 32-bit tại 0x1000F510** (cả alias 0x9000F510 / 0xB000F510): lưu giá trị ghi, đọc lại được, reset về 0, diagnostic hiển thị `BOOT_F510`.
- Chỉ nhận truy cập word, căn hàng, đúng địa chỉ. Truy cập 1/2/8 byte hoặc lệch địa chỉ vẫn báo lỗi. F500 và F510 độc lập.
- Đây là latch bootstrap thử nghiệm, **không** mô phỏng tác dụng phần cứng (liên kết EE core <-> VU0), không giả lập hoàn tất truyền dữ liệu.
- `tests/ps2_cop2_tests.cpp`: lệnh `0x4A000000` nay được bộ số học VU0 thực thi nên không còn là "chưa hỗ trợ"; đổi sang `0x4A0007FF` (thật sự chưa hỗ trợ).
- Thêm `tests/ps2_boot_f510_tests.cpp` (phát lại 5 cặp PC/opcode từ log) và đăng ký trong CMake.

## Kiểm chứng

36/36 bộ kiểm tra qua GCC C++17 `-O1 -Wall -Wextra -Werror`, CLI link được; ASan/UBSan chạy cho f510, boot_mmio, cop2, hardware. Chưa có BIOS thật, chưa build MSVC/Windows. Chưa biết BIOS sẽ dừng ở đâu tiếp theo sau 0x8000E618; hãy chạy lại và gửi log mới.

## Nguồn tham khảo

- psx-place, "Im collecting info about PS2 console's revisions": F510 được ghi trong EE kernel ngay trước khi khởi tạo VU0, có thể liên quan kết nối EE core - VU0; nguồn cộng đồng, chưa xác nhận chính thức.
  https://www.psx-place.com/threads/request-im-collecting-info-about-ps2-consoles-revisions.23276/page-3
- PS2Tek / psdevwiki Memory Map: vùng F5xx chỉ liệt kê D_ENABLER (F520) và D_ENABLEW (F590); F510 không có tài liệu chính thức.
  https://psi-rockin.github.io/ps2tek/ , https://www.psdevwiki.com/ps2/Memory_Map
- Cách xử lý F500 trước đây (PCSX2: thanh ghi không có handler riêng được lưu như word) — xem `PS2_F500_FIX_V282.md`.
