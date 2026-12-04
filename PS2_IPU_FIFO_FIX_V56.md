# AVOPSEMU PS2 — sửa dừng ở ghi quadword vào IPU In-FIFO (0x10007010)

## Phân tích log (avopsemu_ps2_log_1.txt)

- Log trước dừng ở F510; bản v55 đã sửa. Lần chạy mới đi tiếp thêm ~3 800 lệnh (15 941 987 -> 15 945 763) rồi dừng tại `PC=8000E18C`: `PS2 unmapped/read-only write @ 0x10007010`.
- Lệnh gây dừng: `7c820000` = `sq v0,0(a0)`, với `a0 = 0x10007010`. Theo PS2Tek, `0x10007000` là IPU Out FIFO (đọc) và **`0x10007010` là IPU In FIFO (ghi)**.
- KPUTCHAR đã in thêm `# Initialize VIF0 ...` và `# Initialize IPU ...`, tức VU0/VIF0 đã qua; BIOS đang khởi tạo IPU.
- Chuỗi lệnh BIOS (đọc từ trace): ghi `DMA4 CHCR=1` (IPU_TO), `IPU_CTRL = 0x40000000` (RST) rồi chờ bit BUSY (bit 31) về 0, `IPU_CMD = 0` (BCLR) rồi chờ lại, sau đó `lq v0,0(t0)` với `t0 = 0x80016340` và `sq` vào In-FIFO; `t1 = 0x80016390` nên có vẻ BIOS sẽ đẩy 5 quadword (0x50 byte) qua vòng lặp. Số lượng này là suy luận từ hai thanh ghi, chưa thấy lệnh vòng lặp sau đó.
- Đã chạy tới đây: COP2 transfers=223, VU0 reset requests=2, VU1 reset requests=1. GS vẫn chưa bật hiển thị; IOP chưa chạy.

## Thay đổi

- `write128` tới `0x10007010` (kể cả alias KSEG): đưa quadword vào **IPU input FIFO**, giữ nguyên 128 bit, đếm số lần đẩy.
- `IPU_CTRL` bits 0-3 (**IFC**) trả về số quadword đang nằm trong FIFO (theo PS2Tek và PCSX2: `ctrl.IFC = g_BP.IFC`).
- **BCLR** xóa FIFO (PCSX2 `ipuBCLR`: `ipu_fifo.in.clear()`); **IPU_CTRL RST** cũng xóa FIFO (PCSX2 `ipuSoftReset`: `ipu_fifo.clear()`). SETTH không xóa.
- FIFO đầy: dừng rõ ràng (`IPU input FIFO full: no IPU command/decoder consumer implemented`), không âm thầm bỏ dữ liệu, không làm đổi trạng thái.
- Ghi 128-bit vào `0x10007000` (Out FIFO) báo lỗi chỉ-đọc; ghi 32/64-bit vào In-FIFO vẫn bị từ chối như cũ.
- Diagnostic thêm dòng `IPU input FIFO: qwords=N/8 pushes=... clears=...`. Reset EE xóa FIFO.
- **Giả định chưa xác minh:** độ sâu FIFO = 8 quadword (IFC rộng 4 bit nên chứa được). Không tìm thấy nguồn chính thức xác nhận con số 8; hằng số `Ipu::fifo_depth`.
- Chưa có bộ tiêu thụ: không giải mã lệnh IPU (FDEC/VDEC/SETIQ/SETVQ/IDEC/BDEC/CSC...), không có DMA IPU_TO/IPU_FROM, không giả lập BUSY hay hoàn tất.
- Thêm `tests/ps2_ipu_fifo_tests.cpp` (phát lại 38 cặp PC/opcode từ 8000E0F8 đến 8000E18C) và đăng ký trong CMake.

## Kiểm chứng

37/37 bộ kiểm tra qua GCC C++17 `-O1 -Wall -Wextra -Werror`, CLI link được; ASan/UBSan chạy cho ipu_fifo, ipu_boot, boot_f510, vif_register, hardware. Chưa có BIOS thật, chưa build MSVC/Windows.

Điểm dừng kế tiếp chưa biết. Nhiều khả năng sau khi đẩy dữ liệu, BIOS sẽ ghi một lệnh vào `IPU_CMD` (hiện chỉ hỗ trợ BCLR/SETTH nên các lệnh khác sẽ dừng với `IPU MPEG/bitstream command unsupported`) hoặc đẩy quá 8 quadword khiến FIFO đầy. Hãy chạy lại và gửi log mới.

## Nguồn tham khảo

- PS2Tek I/O map: `10007000h` Out FIFO (đọc), `10007010h` In FIFO (ghi); IPU_CTRL: IFC = số quadword trong input FIFO (bits 0-3), RST = bit 30, Busy = bit 31.
  https://israpps.github.io/ps2tek , https://psi-rockin.github.io/ps2tek/
- PCSX2 `pcsx2/IPU/IPU.cpp`: đọc IPU_CTRL đặt IFC; BCLR xóa input FIFO; RST gọi `ipuSoftReset` xóa FIFO.
  https://github.com/PCSX2/pcsx2/blob/master/pcsx2/IPU/IPU.cpp
- PCSX2 issue #2349: vòng lặp chờ bit 31 (BUSY) của IPU_CTRL.
  https://github.com/PCSX2/pcsx2/issues/2349
