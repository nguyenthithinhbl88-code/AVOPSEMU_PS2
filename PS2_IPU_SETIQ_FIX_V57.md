# AVOPSEMU PS2 v57 — sửa dừng ở lệnh IPU_CMD = SETIQ (PC=8000E1D8)

## Phân tích log (avopsemu_ps2_log.txt)

- Log do bản v56 tạo ra nhưng vẫn in nhãn `v54` (nhãn phiên bản trong `diagnostic()` và cửa sổ chưa được cập nhật từ v54; v57 đã sửa nhãn).
- Dừng sau **15 945 782 lệnh** tại `PC=8000E1D8`. Lệnh gây dừng: `aca60000` = `sw a2,0(a1)` với `a1 = 0x10002000` (**IPU_CMD**) và `a2 = 0x50000000`. Thanh ghi lấy từ `3c051000`+`34a52000` (a1) và `3c065000` (a2) trong trace.
- Lệnh cao 4 bit = **5 = SETIQ** (PS2Tek: bit 0-5 FB = số bit bitstream bỏ qua, bit 27 IQM = 0 ma trận intra / 1 non-intra). v56 chỉ hỗ trợ BCLR(0) và SETTH(9) nên ném `IPU MPEG/bitstream command unsupported; only BCLR/SETTH ...` — đó chính là dòng `First stop` trong log.
- Bản v56 đã vượt đúng điểm trước: IPU In-FIFO đầy `qwords=8/8 pushes=8`. Chuỗi BIOS: `lq`/`sq` 8 qword từ bảng ở `0x80016340` rồi ghi SETIQ. Offsets đọc là `0x00,0x10,0x20,0x30` (4 qword khác nhau) rồi `0x40` lặp 4 lần; `r2=r3=1010101010101010:1010101010101010` trong log cho thấy qword tại `0x80016380` toàn byte `0x10`. Suy luận (khớp kích thước ma trận 8x8 byte = 64 byte = 4 qword): 4 qword đầu là ma trận **intra**, 4 qword sau là ma trận **non-intra phẳng 16**. Vậy sau SETIQ intra, BIOS gần như chắc chắn ghi tiếp `0x58000000` (SETIQ non-intra).
- KPUTCHAR vẫn kết thúc ở `# Initialize IPU ...`; COP2/VU0/VU1/BA0 không có thay đổi so với log trước. GS chưa bật hiển thị (`PMODE=0`), IOP chưa chạy.

## Thay đổi

- **SETIQ (lệnh 5):** bỏ qua `FB` bit rồi đọc **64 byte** từ In-FIFO, lưu vào ma trận intra (`ipu.iq`) hoặc non-intra (`ipu.niq`) theo bit 27. Chuỗi bit đọc theo thứ tự byte bộ nhớ, bit 7 của mỗi byte là bit đầu tiên (như `getBits` của PCSX2). Tính từ vị trí `BP` hiện tại (BCLR đặt BP) + FB.
- **SETVQ (lệnh 6):** không có option bit; đọc **32 byte** = 16 mục CLUT RGB16 little-endian vào `ipu.vqclut`. (Không có trong log này; thêm vì cùng họ lệnh nạp bảng, xem mục “Chưa xác minh”.)
- Sau khi đọc: bỏ các qword đã dùng hết khỏi FIFO, `BP` = phần bit lẻ còn lại (`(BP+FB+bits) mod 128`), `IPU_CTRL.IFC` giảm tương ứng. Hoàn tất đồng bộ, đếm lệnh, bật INTC IRQ8 như BCLR/SETTH.
- **Thiếu dữ liệu:** nếu FIFO không đủ `BP+FB+512` bit (SETIQ) hay `BP+256` bit (SETVQ), dừng **rõ ràng** (`IPU SETIQ input FIFO starved: needs N bits ... but holds M`) và **không đổi trạng thái** (FIFO/BP/ma trận/ngắt/bộ đếm giữ nguyên). Chưa mô phỏng BUSY + DMA IPU_TO nên không giả lập chờ.
- Các lệnh còn lại (IDEC, BDEC, VDEC, FDEC, CSC, PACK) vẫn dừng rõ ràng với `...only BCLR/SETIQ/SETVQ/SETTH bootstrap commands implemented`.
- RST (IPU_CTRL) xóa FIFO nhưng giữ ma trận đã nạp (PCSX2 `ipuSoftReset` không xóa `decoder`/bảng); reset EE xóa tất cả. Diagnostic thêm hai dòng `IPU SETIQ intra=.. non-intra=.. SETVQ=..` và `IPU IQ[0..15]=... NIQ[0..15]=... VQCLUT[0..3]=...`.
- Sửa nhãn phiên bản `v54` → `v57` (diagnostic + hai tiêu đề cửa sổ).
- Thêm `tests/ps2_ipu_setiq_tests.cpp` (phát lại 57 cặp PC/opcode từ `8000E0F8` đến `8000E1D8`, kiểm tra ma trận intra = 64 byte đúng từng bit, SETIQ non-intra tiếp theo làm rỗng FIFO; fetch lệch bit BP=4/FB=3 so với tham chiếu độc lập; dừng khi thiếu dữ liệu không đổi trạng thái; SETVQ; lệnh chưa hỗ trợ; RST/reset) và đăng ký trong CMake.

## Kiểm chứng

38/38 bộ kiểm tra qua GCC 13 C++17 `-O1 -Wall -Wextra -Werror` (37 bộ cũ + 1 mới). ASan/UBSan chạy sạch cho ipu_setiq, ipu_fifo, ipu_boot, boot_f510, hardware. Chưa có BIOS thật nên chưa chạy lại 15,9 triệu lệnh; test phát lại đoạn đuôi từ trace trong log với dữ liệu bảng tự dựng (ma trận mặc định MPEG-2 công khai), **không** phải dữ liệu BIOS Sony. Chưa build MSVC/Windows (môi trường Linux).

## Chưa xác minh / lưu ý

- **64 byte (SETIQ) và 32 byte (SETVQ)**: PS2Tek liệt kê option bit nhưng không nêu rõ kích thước trong đoạn tra cứu; con số lấy từ kích thước ma trận lượng tử hóa MPEG-2 (8x8 byte), từ cấu trúc dữ liệu BIOS trong log (4+4 qword) và từ hiểu biết về worker của PCSX2 (không tải lại được tệp `IPU_MultiISA.cpp` trong phiên này). Cần đối chiếu thêm nếu BIOS cho kết quả lạ.
- **IRQ8 sau SETIQ/SETVQ**: giữ cùng chính sách với BCLR/SETTH (PCSX2 phát INTC_IPU ngay cho BCLR/SETTH; với lệnh đi qua worker như SETIQ tôi chưa xác minh trực tiếp từ mã nguồn); `INTC_MASK=1002` trong log nên bit 8 đang bị che.
- `IPU_BP` vẫn chỉ trả `BP` 7 bit (chưa có IFC bit 8-11 / FP bit 16-17 như PS2Tek/PCSX2). Nếu BIOS đọc IPU_BP và dừng/rẽ nhánh lạ, đây là chỗ cần làm kế tiếp.
- Điểm dừng kế tiếp chưa biết. Khả năng cao: BIOS ghi `0x58000000` (đã hỗ trợ), có thể SETVQ/SETTH/BCLR rồi ghi/đọc IPU_CTRL; sau IPU, kernel sẽ đi tới phần chờ **IOP/SIF** (log: `SIF (IOP not running)`, IOP chưa có CPU) — đây là bức tường lớn tiếp theo. Hãy chạy lại và gửi log mới.

## Nguồn tham khảo

- PS2Tek (IPU commands): `05h SETIQ` bit 0-5 FB, bit 27 IQM (0 intra / 1 non-intra); `06h SETVQ` (mục ghi tiêu đề trùng “SETIQ”) không có option bit. https://psi-rockin.github.io/ps2tek/
- PCSX2 `pcsx2/IPU/IPU.cpp`: lệnh SETIQ cộng `val & 0x3F` vào BP trước khi đọc; BCLR/SETTH chạy ngay; BCLR/RST xóa FIFO; `ipuSoftReset` không xóa bảng. https://github.com/PCSX2/pcsx2/blob/master/pcsx2/IPU/IPU.cpp
- Ma trận lượng tử hóa MPEG-2 intra/non-intra 8x8 byte (ISO/IEC 13818-2; mặc định intra 8,16,19,22,... non-intra phẳng 16).
