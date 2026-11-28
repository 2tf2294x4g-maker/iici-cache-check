# IIci Cache Check

A System 7 control panel for the **Macintosh IIci** that checks the cache slot:
is a cache card there, is it actually speeding the Mac up, and are its memory chips healthy?

- **Simple view:** model and Gestalt ID, CPU and clock, card detected, cache switch, measured speed-up.
- **Advanced view:** every Quick Check test on its own line, plus a **Full Test** that writes
  patterns into the card's own data and tag SRAM through Apple's test window
  (`$5200 0000` data, `$5280 0000` tag; *Macintosh IIci Developer Notes*, ch. 4).
- Recognises accelerators such as the DayStar PowerCache (P31) and skips the chip test for them.
- Safe by design: nothing is written to the card unless VM is confirmed off, the cache is confirmed
  off and a restart lock is in place; if the post-test flush fails, the cache stays off until restart.

Full details of every line and colour are in [`Read Me.txt`](Read%20Me.txt).

## Tested

On a real Macintosh IIci, System 7.5.5, VM off (2026-11-28):

| Slot | Result |
|---|---|
| Empty | "No card found" (no response, 1.00x) |
| Apple IIci Cache Card (32 KB) | 1.90x, Full Test all green: data 8192x32, tag 2048x21 |
| DayStar PowerCache P31 (50 MHz) | Recognised as an accelerator, 2.35x |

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

## Screenshots (MAME)

![About box](screenshots/about-box.png)
![Simple view showing an SE/30 (test build)](screenshots/se30-test-build.png)

## License

MIT - see [LICENSE](LICENSE).
