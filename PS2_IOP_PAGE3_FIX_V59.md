# v59 - Fix: unmapped read @ 0xBF803800 (IOP hardware page 3)

Log: PC=8000ef60 `lhu t2,0(v0)` with v0=BF803800 -> "PS2 unmapped read". Physical 1F803800 is in IOP hardware page 3 (1F803000..1F803FFF).
Reference: PCSX2 IopHwRead.cpp Page3: 0x100 = TOOL config switches (0), 0x204 = TOOL board id, all other offsets read/write plain backing memory.
Fix: 4 KiB byte-backed page3 storage (1F803100 reads 0). 1F803200..32FF keeps the strict v32.2 latch behavior. No IOP device semantics modeled.
