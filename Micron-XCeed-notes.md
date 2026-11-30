# How the Micron XCeed IIci-128 works

Source: Bolle's schematic and GAL dumps (U1–U4, ATF16V8B) of the Micron XCeed IIci-128, posted
on 68kMLA. Thanks, Bolle. The dumps are his and are not copied here. The equations were decoded
on 2026-11-30 with [`research/decode_micron.py`](research/decode_micron.py) and are listed in
[`research/Micron-XCeed-GAL-decode.txt`](research/Micron-XCeed-GAL-decode.txt). Pin names come
from a low-resolution schematic image, so a few could be misread. Nothing here has been checked
with a logic analyser.

## Parts

- 4 × 74F245 data buffers, 4 × 74F244 address buffers, 74F257 address mux (burst-line address).
- 2 × IDT 7174 cache-tag RAM: 8K entries, built-in comparator (`MATCH`), and a flash clear (`RESET`).
- 4 × 32K × 8 SRAM: **128 KB** of data, so **16-byte lines** (8K × 16).
- 1 × MT5C6406 16K × 4 SRAM holding a valid bit for each longword of a line (U1 sets and reads them).
- 4 × ATF16V8B: U1 valid bits, U2 write enables, U3 cycle state and retry, U4 `/STERM` and buffer control.
- Solder jumper SJ1 seems to send A16 either to the tag (a 64 KB build) or to the SRAM (128 KB).
  Not confirmed.

## What the GALs do

- **It assumes every read hits.** U4 drives `/STERM` (a fast 68030 cycle) on every read the card
  may cache: `/CIOUT` high (the MMU allows caching), not CPU space (FC0·FC1), no DMA (`/BGACK`), the
  previous cycle was not a miss, and `/CENABLE` was on (sampled on `/AS`).
- **On a miss it asks for a retry.** When the tag doesn't match or the longword isn't valid, U3
  asserts `/HALT` and `/BERR` together, which the 68030 treats as "retry this cycle". U4 remembers
  the miss, so the retried cycle goes to the motherboard. As that data passes, U2 writes the tag
  and all four SRAMs (the line fill).
- **Writes are write-through.** A write that hits updates only the bytes written. U2 picks the
  SRAM from SIZ0/SIZ1 and A0/A1. **A30 appears only here**: a write hit is applied only below
  `$40000000` (RAM space). Reads are kept out of I/O space by `/CIOUT`.
- **Flush.** `/CFLUSH` or `/RESET` clears all 7174 tags at once, so the IIci's flush works.

## What this means for IIci Cache Check

- The card only ever answers a cacheable read. IIci Cache Check probes `$52000000`,
  `$52800000` and `$520F0000` through TT1 with cache-inhibit set (`/CIOUT` asserted). The data and
  tag probes also run with the cache switched off. So the Micron can't answer any of them and
  always shows **no test interface**, as reported (version 1.1: neither probe answered). The Full
  Test is never run on it.
- It obeys `/CENABLE` and `/CFLUSH`, so the on/off timing (1.91x) and the size sweep (128 KB) are
  real measurements of this card.
