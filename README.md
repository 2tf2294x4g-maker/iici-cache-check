# IIci Cache Check

A System 7 control panel for the **Macintosh IIci** that checks the cache slot:
is a cache card there, is it actually speeding the Mac up, how big is its cache, and are its memory
chips healthy?

![Real IIci with the Apple cache card](screenshots/iici-apple-card.png)

- **Simple view:** model and Gestalt ID, processor and clock, external cache detected (with its size),
  cache enabled, measured performance improvement.
- **Advanced view:** every Quick Check test on its own row:
  - **Apple test interface** - a read-only, bus-error-guarded probe of `$5200 0000`;
  - **DayStar probe** - the same read of `$520F 0000` that DayStar's Power Central makes;
  - **Cache capacity** - the cache's size by timing: reads of 1K, 2K, 4K ... 256K blocks, and the
    first block that reads at least 30% slower has overflowed the cache (method suggested by
    zigzagjoe on 68kMLA). Works on any direct-mapped cache, test window or not;
  - cache enabled, speed-up, and a read-back through the cache;

  plus a **Full Test** that writes
  patterns into the card's own data and tag SRAM through Apple's test window
  (`$5200 0000` data, `$5280 0000` tag; *Macintosh IIci Developer Notes*, ch. 4).
- Recognises accelerators such as the DayStar PowerCache (P31) and skips the chip test for them.
- Safe by design: nothing is written to the card unless VM is confirmed off, the cache is confirmed
  off and a restart lock is in place; if the post-test flush fails, the cache stays off until restart.

Full details of every line and colour are in [`Read Me.txt`](Read%20Me.txt).

## Tested

On a real Macintosh IIci, System 7.5.5, VM off (2026-11-28/29):

| Slot | `$52000000` | `$520F0000` | Speed-up | Capacity | Full Test |
|---|---|---|---|---|---|
| Empty | no response | no response | 1.00x | none | not run |
| Apple IIci Cache Card | responding | no response | 1.90x | 32 KB | all green: data 8192x32, tag 2048x21 |
| DayStar PowerCache P31 (50 MHz) | responding | responding | 2.34x | 32 KB | n/a (accelerator) |

A response at `$52000000` means something is in the slot, not that it is an Apple card: the P31
answers there too. The timing sweep and the chip test agree on the Apple card's 32 KB, and the sweep
also sized the P31's cache, which has no Apple test window. With DayStar's Power Central disabled,
the P31's cache doesn't run (1.00x, no cache seen).

The Apple card's tag RAM reads `$FFFF8F00`: address bits 15-31 (above the 32 KB index),
plus status bits 8-11, most likely one valid bit per longword of a 16-byte line.

## Install

Download `IIci Cache Check.bin` (MacBinary) or `IIci Cache Check.dsk` (1.4 MB HFS floppy image)
from the release, and drop the control panel on the System Folder. No restart needed.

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

About box (MAME):

![About box](screenshots/about-box.png)

## License

MIT - see [LICENSE](LICENSE).
