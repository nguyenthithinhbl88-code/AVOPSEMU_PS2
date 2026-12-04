# v60 - Fix: "Only normal VIF0/VIF1 and normal/source-chain GIF DMA implemented @ 0x1000c000"

Log (v58): PC=80006360 after "EE DECI2 Manager version 0.06". The BIOS runs `sw zero,0(0xB000C000)`, `sw zero,0(0xB000C020)`, then `sw 0x184,0(0xB000C000)`.
Physical 1000C000 = D5_CHCR = DMAC channel 5 = SIF0 (IOP->EE); 1000C400 = SIF1; 1000C800 = SIF2.
CHCR 0x184 = STR(bit8) | TIE(bit7) | MOD=1 chain. The emulator treated every channel >2 start as unsupported and stopped the CPU.

Reference: ps2tek (DMAC I/O, SIF/DMA, SIF registers): a SIF0/SIF1 transfer started while its FIFO is empty keeps running until the FIFO receives data.
Also NetBSD/playstation2 dmacreg.h for channel base addresses.

Fix (src/ps2_hardware.cpp, src/ps2_ee.hpp): a D5/SIF0 start is accepted and the channel stays armed (STR remains set). No data, tag, completion or IRQ is fabricated
because the IOP/SIF FIFO is not emulated. Rewriting the same CHCR is a no-op; changing CHCR while active, or D_CTRL cycle-stealing/MFIFO/stall, still stops explicitly.
SIF1, SIF2 and IPU channel starts remain explicit unsupported stops. New counter `sif0_waits` appears in the hardware diagnostic.

Tests: tests/ps2_sif0_dma_tests.cpp (replays the log's register sequence); ps2_hardware_tests no longer expects the SIF0 start to fail.
Result: 40/40 test executables pass (compiled with g++ -std=c++17).

Expected next stop: the BIOS will most likely start SIF1 (D6) and/or poll SIF MSFLG/SMFLG waiting for an IOP reply; both need a real IOP/SIF model.
