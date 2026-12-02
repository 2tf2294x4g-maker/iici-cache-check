# Apple's other IIci cache card tests

Checked 2026-12-01, alongside the disassembly of MacTest Pro 680x0 (1996) in
[`../MacTest-Pro-notes.md`](../MacTest-Pro-notes.md). Each program was searched for the card's test
windows (`$52000000`, `$52800000`), the tag mask `$FFFF8F00`, and any "cache" text. The documents
were read for a cache card test.

## Summary

- **1989–1992: no cache card test** in any Apple diagnostic found.
- **Early 1993: Apple TechStep, CPU Tests Vol. 3**: the first one found. TechStep is a handheld
  tester that drives the IIci ROM's built-in Test Manager over the modem port.
- **May 1995: MacTest Pro 1.2**: "MacIIci Cache Card Test", in the same Vol. 1A module that the
  1996 CD has.

Neither shows which bits or chip failed on screen, and neither checks that the cache actually
speeds anything up.

## What was checked

| Program | Version | Cache card test? |
|---|---|---|
| AppleCAT II/IIx (two disks) | 2.4, 1989 | No (before the IIci) |
| AppleCAT SE/30 | 1.1, 1989 | No |
| MacTest IIcx | 1.0, 1989 | No (before the IIci) |
| MacTest II, MacTest SE/30, MacTest Portable | 1989–91 | No |
| AppleCAT IIcx/IIci | 2.0, 1990 | **No.** It drives the IIci's ROM Test Manager from a second Mac over the modem port. Its RAM tests (Mod 3, reverse Mod 3, March) are the ROM routines MacTest Pro later ran on the card, but here only on main RAM. |
| MacTest cx/ci | 2.0, January 1990 | **No** |
| MacTest Pro (Quadra) | 1.0, February 1992 | No (a Quadra-only disk) |
| MacTest Pro | 1.0.3, March 1993 | Unknown: only its Read Me is online, and it doesn't mention the card |
| **Apple TechStep, CPU Tests Vol. 3** | 1.0, early 1993 | **Yes**, see below |
| **MacTest Pro** | **1.2, May 1995** | **Yes**: Macintosh Tests Vol. 1A, module version 3.0. It is 33,483 bytes, the same size as the 1996 CD's module, so probably the same code (only the sizes were compared). |
| Reconnaissance (recon-68k) | 1.0.34, February 2026 | No: IIci support is listed as "coming soon" |

## TechStep's Cache Card Test

From the *Apple TechStep CPU Tests, Vol. 3 Troubleshooting Guide*, pages 64–65 and Table 2-11.
The test is listed as "Cache – Cache Card Test (IIci only)" and needs only the modem cable.

| Screen | Meaning given | Probable cause given |
|---|---|---|
| `Test PASSED` | | |
| `FAIL: Tag Memory` | A RAM failure in the card's tag memory | Cache card |
| `FAIL: Data Memory` | A RAM failure in the card's data memory | Cache card |
| `FAIL: NoCardFound` | No cache card detected | Not present; not seated; the card |
| `FAIL: Cache Enable` | The test could not enable the card | Cache card |

Extended error messages appear only in TechStep's printed (Report Generator) log. "Cache Enable"
shows that TechStep also checks that the card can be switched on, which MacTest Pro does not.

## Where the copies are

- AppleCAT and MacTest disks (1989–91): Macintosh Repository item 50997.
- MacTest cx/ci 2.0, the MacTest Pro 1.0.3 Read Me: discmaster.textfiles.com, *Eagles Nest Mac
  Collection* disc 1.
- MacTest Pro (Quadra) 1.0: Macintosh Repository item 51535.
- MacTest Pro 1.2: discmaster.textfiles.com, *HolyGrail 1* CD.
- TechStep CPU Tests Vol. 3 Troubleshooting Guide: Macintosh Repository item 73798. The release
  notes are on Apple's *Service Source* CD v1.8 (May 1993).

## Tools

Two small decoders, standard library only:

- [`ndif.py`](ndif.py): Disk Copy 6 (NDIF) images to raw disk images. It reads the 'bcem' chunk
  map from the resource fork and handles ADC compression. The Macintosh Repository AppleCAT set
  keeps the resource forks in PC Exchange `RESOURCE.FRK` files.
- [`dart.py`](dart.py): Apple DART images to raw disk images. It handles LZH ("best"), RLE
  ("fast") and stored blocks.

## An idea, not tried

TechStep, AppleCAT and Recon all work through the IIci ROM's Test Manager (Diagnostic Mode, over
the modem port). The ROM's Mod 3 and March tests run on whatever address range they are given. So
a serial tool could test the card's SRAM at `$52000000` and `$52800000` without booting the Mac.
