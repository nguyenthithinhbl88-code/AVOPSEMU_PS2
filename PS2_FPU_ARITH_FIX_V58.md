# AVOPSEMU PS2 v58 — sửa dừng ở lệnh FPU ADDA.S (PC=8000E570)

## Phân tích log (avopsemu_ps2_log_1.txt, bản v57)

- Bản v57 đã **vượt qua điểm dừng IPU** của v56: dừng sau **15 946 807 lệnh** (so với 15 945 782), KPUTCHAR in thêm `# Initialize FPU ...`.
- Lệnh gây dừng: `46010018` tại `PC=8000E570` = COP1, fmt `S` (0x10), ft=1, fs=0, fd=0, funct `0x18` = **ADDA.S f0,f1** (ACC = f0 + f1). Thông báo trong log: `EE COP1 operation unsupported (register moves only; arithmetic absent) @ 0x46010018`.
- Ngay trước đó là 32 lệnh `44800000..4480F800` = `MTC1 zero,f0..f31` (8000E4F0..8000E56C) — BIOS xóa toàn bộ FPR rồi dùng ADDA.S để xóa thanh ghi tích lũy ACC. Đây là thiếu lệnh CPU, không phải thanh ghi MMIO.
- Kiểm tra kết quả IPU của v57 trong chính log này (xác nhận hướng sửa trước):
  - `IPU SETIQ intra=1 non-intra=1 SETVQ=1 FIFO bits consumed=1280` = 512+512+256 bit, đúng 64+64+32 byte.
  - `IQ[0..15]=8,10,10,13,10,13,16,16,16,16,16,16,1a,18,1a,1b` (hex) = 8,16,16,19,16,19,22,22,22,22,22,22,26,24,26,27: chính là ma trận intra mặc định MPEG-2 theo **thứ tự zig-zag**, `NIQ` toàn `0x10` — khớp ma trận chuẩn.
  - `VQCLUT[0..3]=0,421,842,3e0`: các mục RGB555 little-endian hợp lý (0x0421, 0x0842 là các bước xám), nên cách đọc 16 mục × 16 bit của SETVQ là hợp lý.
- COP2/VU0/VU1, BA0, GS, IOP: không đổi so với log trước (GS chưa bật hiển thị `PMODE=0`, IOP chưa chạy).

## Thay đổi

Thêm **số học FPU đơn chính xác của EE** (`Ee::cop1_arith`, `src/ps2_cop1.cpp`) thay vì chỉ ADDA.S, vì BIOS/kernel sẽ dùng cả họ lệnh này ngay sau bước khởi tạo:

- ADD.S, SUB.S, MUL.S, DIV.S, SQRT.S, RSQRT.S, ABS.S, NEG.S, MAX.S, MIN.S.
- Dạng ACC: ADDA.S, SUBA.S, MULA.S, MADD.S, MSUB.S, MADDA.S, MSUBA.S (thêm `Ee::fpu_acc`, reset về 0, in trong diagnostic).
- CVT.W.S (cắt về 0, bão hòa ngoài miền), CVT.S.W.
- C.F, C.EQ, C.LT, C.LE (đặt/xóa FCR31.C; BC1T/F đã có từ v35 đọc bit này).
- Mô hình số của EE: không có NaN/Inf/denormal. Toán hạng exponent 0 đọc thành ±0, exponent 255 đọc thành ±Fmax (0x7F7FFFFF). Kết quả tràn → ±Fmax, đặt cause O (0x8000) + sticky SO (0x10); kết quả denormal → ±0, đặt U (0x4000) + SU (0x8). Cờ cause O/U được xóa ở phép toán không tràn. DIV chia 0: D|SD (hoặc I|SI nếu 0/0) và kết quả ±Fmax; SQRT/RSQRT số âm: I|SI và dùng |x|; RSQRT chia 0: D|SD.
- Mã hóa không hợp lệ vẫn **dừng rõ ràng, không đổi trạng thái**: trường không dùng khác 0 (ADDA fd≠0, ABS/NEG/CVT ft≠0, SQRT fs≠0, C.cond fd≠0), fmt D (double không có trên EE), funct ngoài bảng EE, Status.CU1=0.
- Thông báo dừng đổi thành `EE COP1 operation unsupported (register moves and EE single-precision arithmetic only)`.
- Ba test cũ dùng `0x46000000` (ADD.S) làm ví dụ "chưa hỗ trợ" đã đổi sang `0x4600003F` (funct không tồn tại trên EE).
- Sửa nhãn phiên bản → v58.
- Thêm `tests/ps2_fpu_arith_tests.cpp`: phát lại 33 lệnh từ log (`8000E4F0`..`8000E570`, FPR khởi tạo khác 0 để chứng minh MTC1 xóa), kiểm tra giá trị chính xác từng lệnh, ACC, tràn/underflow/cờ sticky, DIV/SQRT/RSQRT đặc biệt, MAX/MIN, CVT, compare + BC1T, các mã hóa không hợp lệ không đổi trạng thái; đăng ký trong CMake.

## Kiểm chứng

39/39 bộ kiểm tra qua GCC 13 C++17 `-O1 -Wall -Wextra -Werror` (37 bộ gốc + ipu_setiq của v57 + fpu_arith mới). ASan/UBSan sạch cho fpu_arith, cop1, ee, boot_progress, ipu_setiq. Chưa có BIOS thật nên chưa chạy lại ~15,9 triệu lệnh; test phát lại đúng đoạn đuôi từ trace. Chưa build MSVC/Windows.

## Chưa xác minh / sai khác đã biết

- **Làm tròn:** dùng làm tròn gần nhất của host; FPU EE thật cắt về 0 (chỉ khác ở bit cuối của mantissa). Cách làm này theo PCSX2; kết quả bit-exact so với phần cứng chưa được kiểm chứng. Mỗi bước tính đi qua biến `volatile float` để host không gộp thành FMA hay dùng độ chính xác mở rộng.
- **DIV.S** không xóa cause D/I khi bắt đầu (theo PCSX2); RSQRT/SQRT thì xóa. Nếu chương trình phụ thuộc cờ cause sau DIV, cần đối chiếu tài liệu EE Core Instruction Set.
- Không có ngoại lệ FPU (FCR31 enable bit không được dùng), không mô phỏng độ trễ/pipeline.
- Điểm dừng kế tiếp chưa biết. Sau `Initialize FPU` BIOS thường tiếp tục các bước khởi tạo kernel khác; tiếp đó sẽ là phần chờ **IOP/SIF** (log: `SIF (IOP not running)`, IOP chưa có CPU) — bức tường lớn tiếp theo. Hãy chạy lại và gửi log mới.

## Nguồn tham khảo

- PCSX2 `pcsx2/FPU.cpp` (hành vi: toán hạng denormal/Inf→0/±Fmax, kiểm tra tràn/underflow, cờ FCR31 C/I/D/O/U/SI/SD/SO/SU, MAX/MIN theo thứ tự số nguyên có dấu, CVT.W bão hòa). https://github.com/PCSX2/pcsx2/blob/master/pcsx2/FPU.cpp — chỉ dùng làm tham chiếu hành vi, không sao chép mã.
- PS2Tek (bảng lệnh COP1: ADD 00, SUB 01, MUL 02, DIV 03, SQRT 04, ABS 05, MOV 06, NEG 07, RSQRT 16, ADDA 18, SUBA 19, MULA 1A, MADD 1C, MSUB 1D, MADDA 1E, MSUBA 1F, CVT.W 24, MAX 28, MIN 29, C.F 30, C.EQ 32, C.LT 34, C.LE 36). https://psi-rockin.github.io/ps2tek/
- EE Core User's Manual, chương FPU. https://docs.alexrp.com/mips/ee.pdf
