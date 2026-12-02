# What Apple's MacTest Pro does with the IIci cache card

Source: Apple MacTest Pro (680x0) CD-ROM 691-0590-E, February 1996 (Internet Archive item
`apple-mactest-pro-680x0-cd-rom-691-0590-e-1996`). Module: **Macintosh Tests Vol. 1A**
(`tmod`/`Bart`, 33,483 bytes). The module's resources are compressed with MindVision VISE
(header `$A89F000C`); its own decompressor is `CODE 10000`. Function names below come from the
MacsBug symbols left in the code. Read on 2026-11-29 by disassembly; nothing here has been run on
the real IIci yet.

## Where it sits

Vol. 1A has two groups:
1. Logic Board Components Test: ROM Checksum, FPU, SCSI, Sound, PRAM, Video Controller (RBV),
   Internal Cache (the 68030's own cache: long/word/byte tests), VIA, SCC.
2. **MacIIci Cache Card Test**: one test, "Cache Card test".

The module refuses to run with VM on or under A/UX.

## 1. Presence check: `IIciCacheCardIsThere()`

The group is added only if **both** of these hold:
- Gestalt machine type = **11** (IIci), and
- a bus-error-guarded read answers at **$52000000** (data SRAM window) **and** at
  **$52800000** (tag SRAM window).

The guarded read (KODE 5 "Optima", jump-table A5+242):
- SR = $2700 (all interrupts masked);
- 68030 instruction and data caches off (HWPriv 0 and 2);
- reads RBV port B through VIA2Base ($0CEC) and keeps bits 0 and 3;
- external cache off (HWPriv 5, DisableExtCache);
- `SwapMMUMode` to 32-bit;
- bus-error vector (VBR+8) pointed at a handler that sets a flag and resumes;
- one `MOVEM.L (a3),d2` read of the address;
- vector and MMU mode restored;
- **only if RBV bit 0 was 0** (cache was on): 030 D and I caches on, FlushExtCache (HWPriv 6),
  EnableExtCache (HWPriv 4).
  Side effect: if the external cache was off on entry, the 030 caches are also left off.

## 2. Chip tests: `do_IIciCacheCardTest()`

Four sub-tests run in order and stop at the first failure. Each fills an 18-byte parameter block
(word 0, flags word, start, end, result, word 0) and calls ROM trap **$A06B** with selector **5**
(wrapper A5+234), with the same cache-off / 32-bit / interrupts-masked setup as above.

| MacTest routine | Range | Flags | ROM tests run |
|---|---|---|---|
| `IIciCacheCardTagRam` | $52800000–$52808000 (32 KB) | $C080 | March (+ bit 15, an empty stub) |
| `IIciCacheCardRam1` | $52000000–$52008000 (32 KB) | $0480 | Mod-3, ascending |
| `IIciCacheCardRam2` | $52000000–$52008000 | $2080 | Mod-3, descending |
| `IIciCacheCardRam123` | $52000000–$52008000 | $6480 | Mod-3 up + Mod-3 down + March |

- **Tag result is ANDed with `$FFFF8F00`** before it counts as a failure. This is the same mask
  IIci Cache Check measured on the real Apple card on 2026-11-28 (address bits 15–31 plus status
  bits 8–11), which independently confirms our tag-layout reading.
- The data RAM result is used unmasked (all 32 bits must work), same as ours.

## 3. The ROM's selector-5 memory tests (IIci ROM $368CADFE)

Trap $A06B → ROM $40843A60. It is a small diagnostic dispatcher (sets its own VBR, raises the IPL).
Selector 5 reads the flags word: **bits 8–15 each select one test** (table at $408438DE), and the
**low byte is a pass count** (MacTest passes $80 = 128 passes). The result is the OR of every
failing bit. Bit 15 also appears to restart the loop once it is cleared (not traced further).

| Bit | ROM address | Test |
|---|---|---|
| 8 | $40844660 | (calls a ROM routine at $408431C0, not traced) |
| 9 | $4084466E | data bus: walking 1 / walking 0 on two longs, 256 rotations |
| **10** | $408446BC | **Mod-3 ascending**: fill with the 3-long pattern `6DB6DB6D B6DB6DB6 DB6DB6DB`, then an XOR chain pass through memory, then check the last 3 longs |
| 11 | $408449C0 | address lines: writes each power-of-two offset with its own value and checks for aliasing (main RAM) |
| 12 | $408448E2 | ROM checksum (4 byte lanes) |
| **13** | $408447D8 | **Mod-3 descending**: the same, top-down |
| **14** | $4084496E | **March**: write 0 ↑; read 0 / write 1s ↑; read 1s / write 0 ↓; read 0 / write 1s ↑; read 1s / write 0 ↓; read 0 ↑ |
| **15** | $40844A5A | **empty**: returns "pass" without testing anything |

## What this means for IIci Cache Check

- **Same addresses and spans**: data 32 KB at $52000000, tag 32 KB at $52800000.
- **Same tag mask** ($FFFF8F00).
- **MacTest checks the tag window as well as the data window before it calls a card present.**
  We probe $52000000 only (plus DayStar's $520F0000). A $52800000 probe could separate cards
  better: the P31 answers at $52000000, and nobody knows yet whether it answers at $52800000.
- **Algorithms**: MacTest's data test = Mod-3 up, Mod-3 down, March, each 128 times; its tag test
  = March. These catch coupling and address faults that a simple fill-and-check misses.
- **MacTest has no timing test**. It never checks that the cache actually caches. That is still
  only covered by our speed-up and capacity rows.
- **Its restore logic is a bit careless**: the 030 caches are left off if the external cache was
  off on entry. We already restore the state we found.

## Apple's other cache card tests

MacTest Pro was not the first. Apple's handheld TechStep tester had a "Cache Card Test (IIci only)"
in CPU Tests Vol. 3 (early 1993), run through the ROM's Test Manager over the modem port. It
reports `FAIL: Tag Memory`, `FAIL: Data Memory`, `FAIL: NoCardFound` or `FAIL: Cache Enable`.
MacTest Pro 1.2 (May 1995) already has the module described above. No Apple diagnostic from
1989–92 that we found tests the card. Details and sources:
[`research/Other-diagnostics-checked.md`](research/Other-diagnostics-checked.md).
