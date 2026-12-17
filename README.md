# IIci Cache Check

A System 7 control panel for the **Macintosh IIci** that checks the cache slot:
is a cache card there, is it actually speeding the Mac up, how big is its cache, and are its memory
chips healthy?

![Real IIci with the Apple cache card](screenshots/iici-apple-card.png)

- **Simple view:** model and Gestalt ID, processor and clock, external cache detected (with its size),
  cache enabled, measured performance improvement.
- **Advanced view:** every Quick Check test on its own row:
  - **Apple test interface** - read-only, bus-error-guarded probes of `$5200 0000` (data) and
    `$5280 0000` (tag); "Data + tag" is the rule Apple's MacTest Pro uses to call a card present;
  - **DayStar probe** - the same read of `$520F 0000` that DayStar's Power Central makes;
  - **Cache capacity** - the cache's size by timing: reads of 1K, 2K, 4K ... 256K blocks, and the
    first block that reads at least 30% slower has overflowed the cache (method suggested by
    zigzagjoe on 68kMLA, after David Cook's cache-size tests). Works on any direct-mapped cache,
    test window or not;
  - cache enabled, speed-up, and a read-back through the cache;

  plus a **Full Test** of the card's own data and tag SRAM through Apple's test window
  (`$5200 0000` data, `$5280 0000` tag; *Macintosh IIci Developer Notes*, ch. 4): our pattern
  test, then the Mod-3 up, Mod-3 down and March tests MacTest Pro runs on this card (see
  [`MacTest-Pro-notes.md`](MacTest-Pro-notes.md)). Apple's own cache card tests were TechStep
  (1993) and MacTest Pro (by 1995); neither names the failing bits on screen or times the cache
  (see [`research/Other-diagnostics-checked.md`](research/Other-diagnostics-checked.md)).
- **Click any row** for what it checks and what its answer means, or a **big light** for a summary
  of the rows that aren't green.
- **Test x128**: hold Option in Advanced and Run Test becomes Test x128, which repeats every chip
  test 128 times, as MacTest Pro does, to catch intermittent faults (about 3 minutes on a IIci;
  click to stop). A failure names the failing bits by byte lane, e.g. "bits 8-15": the data path
  is four byte-wide SRAMs, so a lane points at one chip.
- **Copy Report** puts every row and the raw measurements on the clipboard as text, ready for a
  forum post: date, System, addressing mode, RAM, read times, RBV bits, probe answers, the timing
  of every block in the capacity sweep, the chip layout and any failure.
- Recognises accelerators such as the DayStar PowerCache (P31) and skips the chip test for them.
- Safe by design: nothing is written to the card unless both test windows answer, VM is confirmed
  off, the RBV register bit confirms the cache is off, and a restart lock is in place. If the
  post-test flush fails, the panel won't turn the cache back on and asks you to restart.
- Green "Passed" needs Apple's whole 32 KB layout (data 8192 x 32 at 4-byte steps, tags 2048 at
  16-byte steps, tag bits `$FFFF8F00`), so a dead address line shows yellow instead of passing.

Full details of every line and colour are in [`Read Me.txt`](Read%20Me.txt).

## Tested

On a real Macintosh IIci (25 MHz), System 7.5.5, VM off, version 1.1.1 (2026-11-30):

| Slot | Test interface | `$520F0000` | Speed-up | Capacity | Full Test |
|---|---|---|---|---|---|
| Empty | no response | no response | 1.00x | none | not run |
| Apple IIci Cache Card | data + tag | no response | 1.89x | 32 KB | all green: data 8192x32, tag 2048x21 |
| DayStar PowerCache P31 (50 MHz) | data + tag | responding | 2.35x | 32 KB | n/a (accelerator) |

Version 1.1.2 on the same Mac and Apple card: Test x128 ran 128 clean passes in about 3 minutes,
and the report's sweep read about 41 ms per block from 1K to 32K, then 98-101 ms from 64K up
(2.3-2.4x): a sharp step at the card's 32 KB.

Reported on 68kMLA (System 7.1, version 1.1):

| Card | Speed-up | Capacity | Chip test |
|---|---|---|---|
| ATTO Cache C1 64 KB | 1.90x | 64 KB | no test access |
| Micron Xceed 128 KB | 1.91x | 128 KB | no test access |
| DayStar FastCache IIci 64 KB | 1.91x | 64 KB | no test access |

The Micron can't answer any probe: it only responds to reads the CPU may cache, and our probes
are cache-inhibited. See [`Micron-XCeed-notes.md`](Micron-XCeed-notes.md), from Bolle's schematic
and GAL dumps.

A response at the test interface means something is in the slot, not that it is an Apple card: the
P31 answers there too. The timing sweep and the chip test agree on the Apple card's 32 KB, and the sweep
also sized the P31's cache, which has no Apple test window. With DayStar's Power Central disabled,
the P31's cache doesn't run (1.00x, no cache seen).

The Apple card's tag RAM reads `$FFFF8F00`: address bits 15-31 (above the 32 KB index),
plus status bits 8-11, most likely one valid bit per longword of a 16-byte line.

## Install

Download `IIci-Cache-Check-1.1.3.bin` (MacBinary) or `IIci-Cache-Check-1.1.3.dsk` (1.4 MB HFS floppy image)
from the release, and drop the control panel on the System Folder. No restart needed.

If the Finder still shows the old black-and-white icon after an update, rebuild the desktop
(hold Command-Option at startup).

## Build

Needs [Retro68](https://github.com/autc04/Retro68) built at `~/Retro68-build`, and Python 3.

```sh
./build.sh
```

Output goes to `build/`.

## Screenshots

On a real IIci (captured on the Mac with Command-Shift-3):

![Empty slot](screenshots/iici-empty-slot.png)
![DayStar PowerCache P31](screenshots/iici-daystar-p31.png)

Click a big light for a summary:

![Summary popup](screenshots/summary-popup.png)

About box (MAME):

![About box](screenshots/about-box.png)

## Credits

The colour icon (version 1.1.3 and later) is by **slomacuser**, who drew it for IIci Cache Check.
The original icon file is in [`icon/`](icon/); `make_icon.py` turns it into the control panel's
icon resources at build time.

The Micron XCeed notes come from **Bolle**'s schematic and GAL dumps.

The cache-size sweep follows **David Cook**'s cache-size utility and his tests of the Apple, ATTO,
DayStar and Micron cards ([68kMLA thread](https://68kmla.org/bb/threads/mac-iici-cache-card-questions.36690/page-3)),
as suggested by **zigzagjoe**.

## License

MIT - see [LICENSE](LICENSE).
