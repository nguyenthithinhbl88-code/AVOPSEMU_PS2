# v61 - Diagnosis: EE spins forever polling SIF SMFLG (0x1000F230)

Log (v58 build, 1,429,403,024 instructions, "First stop:" empty): the last-64 trace is a tight loop
80005ef8..80005f5c (stable double-read of 0xB000F230) -> 80006308 `jal 80005ef8` -> 80006310 `and v0,v0,s0` (s0=0x10000)
-> 80006314 `beq v0,zero,80006308`. The EE is waiting for SMFLG bit 0x10000 = SIF_STAT_SIFINIT.

This is NOT an EE CPU bug: the branch/delay-slot behaviour is correct. SMFLG (EE 1000F230 / IOP 1D000030) is set by the IOP
(SIFINIT 0x10000, CMDINIT 0x20000, BOOTEND 0x40000) and the EE can only clear bits. The IOP/SIF is not emulated, so the bit can never appear.

References: ps2tek "SIF Registers" (SMFLG: EE writes mask/clears), ps2sdk sifdma.h/sifman.h (SIF_STAT_* values),
Linux PS2 sif.h (SIF_SMFLAG 0x1000f230 = IOP to EE flag).

Fix (src/ps2_hardware.cpp, src/ps2_ee.hpp): count consecutive unchanged CPU reads of SMFLG; any EE write to a SIF register resets the counter.
After 200000 unchanged reads the EE stops explicitly with a message naming SMFLG and the missing IOP flag (no flag is fabricated).
Diagnostic adds "SIF SMFLG polls: total / consecutive unchanged".

Tests: tests/ps2_sif_smflg_poll_tests.cpp replays the log's loop (stops explicitly; exits if bit already set; EE SIF write resets counter).
Result: 42/42 test executables pass (g++ -std=c++17).

Next real step: a minimal IOP/SIF model (IOP sets SMFLG |= 0x10000, then SIF0/SIF1 DMA and SIFCMD handshake).
