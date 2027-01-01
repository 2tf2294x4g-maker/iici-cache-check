# IIci Cache Check

A System 7 control panel for the **Macintosh IIci** that checks the cache slot:
is a cache card there, is it actually speeding the Mac up, how big is its cache, and are its memory
chips healthy?

![Real IIci with the Apple cache card](screenshots/iici-apple-card.png)

*A real IIci with the Apple card, after 128 passes of the chip tests.*

- **Simple view:** model and Gestalt ID, processor and clock, external cache detected (with its size),
  cache enabled, measured cache speed-up.
- **Advanced view:** the details behind the Quick Check (it runs nothing by itself):
  - **Apple test window** - read-only, bus-error-guarded probes of `$5200 0000` (data) and
    `$5280 0000` (tag); "Data + tag" is the rule Apple's MacTest Pro uses to call a card present;
  - **DayStar probe** - the same read of `$520F 0000` that DayStar's Power Central makes;
  - **Measured capacity** - the cache's size by timing: reads of 1K, 2K, 4K ... 256K blocks, and the
    first block that reads at least 30% slower has overflowed the cache (method suggested by
    zigzagjoe on 68kMLA, after David Cook's cache-size tests). Works on any direct-mapped cache,
    test window or not. From 1.1.5, **click this row for a graph** of those timings (see
    [The capacity graph](#the-capacity-graph));
  - the register bit that controls the cache, the raw read times with the cache on and off, and
    a read-back through the cache;

  plus, when you click **Run All Tests**, a **Full Test** of the card's own data and tag SRAM through Apple's test window
  (`$5200 0000` data, `$5280 0000` tag; *Macintosh IIci Developer Notes*, ch. 4): our pattern
  test, then the Mod-3 up, Mod-3 down and March tests MacTest Pro runs on this card (see
  [`MacTest-Pro-notes.md`](MacTest-Pro-notes.md)). Apple's own cache card tests were TechStep
  (1993) and MacTest Pro (by 1995); neither names the failing bits on screen or times the cache
  (see [`research/Other-diagnostics-checked.md`](research/Other-diagnostics-checked.md)).
- **Click any row** for what it checks and what its answer means, or a **big light** for a summary
  of the rows that aren't green.
- **Test x128**: hold Option in Advanced and Run All Tests becomes Test x128, which repeats every chip
  test 128 times, as MacTest Pro does, to catch intermittent faults (2 to 3 minutes on a IIci;
  click to stop). From 1.2.1 both are offered only where the chip test can run: a IIci with a card that isn't an
  accelerator, and Virtual Memory off. Everywhere else the button stays Run Quick Test. A failure names the failing bits by byte lane, e.g. "bits 8-15": the data path
  is four byte-wide SRAMs, so a lane points at one chip.
- On a black-and-white or grey screen the lights become shapes: solid, X, half-filled, striped, empty.
- **Copy Report** puts every row and the raw measurements on the clipboard as text, ready for a
  forum post: date, System, addressing mode, RAM, read times, RBV bits, probe answers, the timing
  of every block in the capacity sweep, the chip layout and any failure.
- Recognises accelerators such as the DayStar PowerCache (P31) and skips the chip test for them.
- From 1.1.4: the bold name and the picture at the top show the card it found - Apple 32K, DayStar FastCache 64K,
  Micron Xceed 128K, ATTO Cache C1 or DayStar PowerCache - or "NO CARD", or "?" when the
  measurements match none of them. It is the closest match to the cards in the tables below, not an
  identification: a different card that measures the same gets the same picture. With Virtual
  Memory on the probes can't run, so it shows "?".
- If the match is wrong or "?", click the picture and pick your card from the menu. That changes the
  picture and adds a "User-selected card" line to Copy Report; no test result changes, and it goes back to
  Automatic when the panel is reopened. A report from a card we haven't measured is very welcome.
  From 1.1.7 the menu also has Bolle's Micron clone and the newer Technology Works 64K board.
- From 1.1.7: on a Mac that isn't a IIci, the startup icon and the picture in the panel are crossed out.
  From 1.2 a IIsi isn't, since it takes a IIci cache card through an adapter.
- Safe by design: nothing is written to the card unless both test windows answer, VM is confirmed
  off, the RBV register bit confirms the cache is off, and a restart lock is in place. If the
  post-test flush fails, the panel won't turn the cache back on and asks you to restart.
- From 1.1.4: a card that is there but not caching is reported as such ("Card present but NOT
  caching") and its chips are still tested, so a bad chip can be found. Earlier versions could call
  an Apple card in that state "no response" and skip the chip test.
- Green "Passed" needs Apple's whole 32 KB layout (data 8192 x 32 at 4-byte steps, tags 2048 at
  16-byte steps, tag bits `$FFFF8F00`), so a dead address line shows yellow instead of passing.

Full details of every line and colour are in [`Read Me.txt`](Read%20Me.txt).

## Other Macs (new in 1.2)

- **Other 68030 Macs** (IIfx, SE/30, IIx, IIcx...): the panel finds a cache and its size by timing the Mac's own memory.
  No cache hardware is touched, and it doesn't guess which card is fitted, but you can pick yours from the picture's menu.
- **IIsi with a IIci cache card in an adapter (experimental):** opening the panel only times memory. **Run Quick Test**
  turns the cache on and off with Apple's documented System calls, times both, reads the card's addresses to name the
  card, and puts the cache back as it was. Nothing is written to the card. Each step is named on screen, so a freeze
  shows where it happened. The IIsi's board doesn't wire the RBV's cache bits to the slot, so the adapter has to act on
  them; **Bolle** explained on 68kMLA how that adapter does it.
- **The chip test (Full Test) still runs on a IIci only.** On other Macs that part of the Advanced view says
  "Not run - IIci only".

Version 1.2 also fixes these problems of 1.1.7 and earlier:
- **Error -192 on small screens** (SE/30, or 512x384): the panel could stop opening after its window was moved and then
  closed in the Advanced view. If your copy already gives this error, throw it away and use a fresh one.
- **The empty grey strip** on the right of the window on those screens.
- **A crash on Macs with a 68020 or better but no Color QuickDraw,** such as a Plus or SE with an accelerator: the panel
  stopped with "unimplemented trap" when opened. Reproduced and fixed in emulation, on a Macintosh Portable with the
  panel's processor check taken out; not tried on a real accelerated Mac.

A window that sits too low now moves up while Advanced is open.

**New in 1.2.1:** the Advanced view is the same on every Mac. Where the screen is too short for it (SE/30, or 512x384) the
part below the buttons has a scroll bar; 1.2 cut off the bottom of it on a IIci with a 512x384 screen. A thick line now
separates the Simple part from the rest. The tests themselves haven't changed.

1.2.1 also fixes **Test x128**: a quick click often didn't stop it, and could start it again afterwards. Each pass now runs
in short steps, so one click stops it and the mouse moves more freely. The stop was checked on a real IIci with the Apple card, where the
full 128 passes took about 2 minutes 15 seconds.

![Advanced view on an SE/30](screenshots/se30-p31.png)
![The same, scrolled to the bottom](screenshots/se30-p31-scrolled.png)

*Version 1.2.1 on a real SE/30 with a DayStar PowerCache P31 in Bolle's adapter: the Advanced view at the top, and scrolled to the bottom.*

## The capacity graph

New in 1.1.5. In the Advanced view, click **Measured capacity** (the row with the small graph symbol):

![Capacity graph of the Apple cache card on a real IIci](screenshots/capacity-graph-apple.png)

*The Apple IIci Cache Card on a real IIci.*

- The **line** is read speed with the cache on, for blocks of 1K to 256K. Each square is a measured size;
  nothing is measured between them. It drops after the last block that fits in the cache.
- The **grey area** is the speed with the cache switched off, timed in the same block of memory. Above
  it is what the cache adds.
- The line can drop **below** the grey: a block too big for the cache misses every time, and in this
  test a miss costs more than having the cache off. The Apple card, the ATTO and the P31 all do this.
- With no cache, the line stays level with the top of the grey.
- If the cache can't be switched off, there is no true baseline, so the grey is left out and the text says why.

This is a test that finds the cache's size, not a measure of how fast programs run.

## Tested

Version 1.2.1 changes the panel's layout and its Run button, not the tests. Version 1.2 (2026-12-27) is the same code as
test version 1.2b11. Results from real Macs, with the test version each one ran:

| Real Mac | Version | Result |
|---|---|---|
| IIci, Apple card | 1.2.1 | 157,008 / 298,913 us, 1.90x, 32 KB, 128 clean chip-test passes |
| IIci, DayStar PowerCache P31 | 1.2b3 | 88,868 / 208,904 us, 2.35x, 32 KB, 50 MHz |
| IIci, empty slot | 1.2b4 | 299,397 / 299,881 us, 1.00x, no card detected |
| SE/30, no card | 1.2.1b3 | 16 MHz, no cache seen |
| SE/30, Bolle's adapter + DayStar PowerCache P31 | 1.2.1 | 50 MHz, 32 KB found by timing, 3.12x and 3.16x in two runs. No error -192 after moving the window and closing it in Advanced. Earlier, with a ROM-inator II, 128K of reads: 22.8 ms inside the cache, 72.5 ms past it (1.2b11), 56.5 ms with PowerCache off (1.2b6) |
| IIfx | 1.2b3 | 32 KB (its built-in cache), 1.86x, 40 MHz |
| IIsi (20 MHz), Bolle's adapter + DayStar FastCache | 1.2b6 | 196,922 / 375,311 us in 32-bit mode, 196,989 / 375,646 us in 24-bit mode, 1.91x, 64 KB, cache put back on after the test (slomacuser) |
| IIsi (25 MHz), Bolle's adapter + DayStar FastCache | 1.2b5 | 156,343 / 297,840 us, 1.91x, 64 KB (slomacuser) |
| IIsi, no card (25 MHz) | 1.2b4 | no cache, overclock read correctly (Fizzbinn) |
| IIsi, DayStar adapter + FastCache | 1.2b4 | 64 KB detected; then froze after a click, and the Mac had trouble starting afterwards, cause not known (Fizzbinn) |

The two times are for the same reads with the cache on / off. The IIci's timing tests haven't changed since 1.2b3, and
the chip tests only in how the 128 passes are split into steps (1.2.1).
Since 1.2b6 the IIsi's cache is only switched after a click on **Run Quick Test**; that freeze hasn't been retested.

Version 1.1.7 (2026-12-21) has a new startup icon and touched-up card pictures, and fixes a crash at startup. Up to
1.1.6 the startup icon used routines that only exist with System 7 and Color QuickDraw without checking for them,
so on System 6 the Mac stopped with "unimplemented trap" at every startup (seen on an emulated IIci with System
6.0.8). A Plus or SE with a 68020 or 68030 accelerator should do the same on System 7 (found by reading the code,
not tried). From 1.1.7 the startup icon checks for both: it draws nothing on System 6, and only the black-and-white
icon without Color QuickDraw. The tests themselves don't change. Checked on a real IIci with the DayStar P31 and
System 7.0.1, and in emulation: IIci on System 6.0.8, 7.0.1 (colour, black and white, 32-bit, Virtual Memory) and
7.5.5, and a Macintosh Portable on 7.0.1.

Version 1.1.6 changes only what happens on a 68000 Mac. That was checked on an emulated Macintosh Portable (System
7.5.5), and an emulated IIci gives the same results as 1.1.5. It hasn't been run on a real Mac.

Version 1.1.5 adds the capacity graph, checked on the same IIci (2026-12-18, test version 1.1.5b2; only the version
number has changed since). Read off the graphs, in million reads a second:

| Slot | Fits in the cache | Cache off (the grey) | Too big for the cache | Drop after |
|---|---|---|---|---|
| Empty | - | about 1.75 | about 1.75 | no drop |
| Apple IIci Cache Card | about 3.2 | about 1.75 | about 1.35 | 32K |
| DayStar PowerCache P31 (50 MHz) | about 5.7 | about 2.4 | about 2.0 | 32K |

Both cards were also checked on a black-and-white screen, and the Apple card passed the Full Test again.

**David Cook** ran 1.1.5 on another IIci with a 64 KB card and posted it on 68kMLA (2026-12-18). The panel
named the card as the ATTO Cache C1 by itself: 1.90x (164,127 / 312,255 us), 64 KB. The line runs at about
3 million reads a second up to 64K, then drops to about 1.3, below the cache-off level of about 1.6:

![ATTO Cache C1 in David Cook's IIci](screenshots/iici-atto-c1.png)
![Capacity graph of the ATTO Cache C1](screenshots/capacity-graph-atto.png)

*Screenshots by David Cook, used with permission.*

On a real Macintosh IIci (25 MHz), System 7.5.5, VM off, version 1.1.4 (2026-12-18):

| Slot | Test window | `$520F0000` | Read time, cache on / off | Speed-up | Capacity | Full Test |
|---|---|---|---|---|---|---|
| Empty | no response | no response | 299,239 / 300,167 us | 1.00x | none | not run |
| Apple IIci Cache Card | data + tag | no response | 157,653 / 299,450 us | 1.90x | 32 KB | all green, 128 passes: data 8192x32, tag 2048x21 |
| DayStar PowerCache P31 (50 MHz) | data + tag | responding | 88,825 / 208,705 us | 2.35x | 32 KB | n/a (accelerator) |

Each was named correctly, and the lights show as shapes on a black-and-white screen. No faulty card was
available: the fault messages have been checked with simulated results only.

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

Download `IIci-Cache-Check-1.2.1.bin` (MacBinary) or `IIci-Cache-Check-1.2.1.dsk` (1.4 MB HFS floppy image)
from the release, and drop the control panel on the System Folder. No restart needed.

**68000 Macs (Plus, SE, Classic, Portable, PowerBook 100): don't use 1.1.5 or earlier there.** Those versions crash
when opened, and if they are in Control Panels their startup icon crashes the Mac at every startup. To recover,
restart holding Shift (extensions off) and take IIci Cache Check out of Control Panels. From 1.1.6 the panel says it
needs a 68030 and stops, and the startup icon is skipped. IIci owners don't need to update for this.

**System 6: don't use 1.1.6 or earlier.** Their startup icon stops the Mac at every startup there. To recover,
restart holding Shift and take IIci Cache Check out of the System Folder. From 1.1.7 no icon is
drawn on System 6. The panel itself needs System 7.

If the Finder still shows the old black-and-white icon after an update, rebuild the desktop
(hold Command-Option at startup).

**IIsi with a cache card:** the test there is experimental. Save your work and turn Virtual Memory off first.

## Build

Needs [Retro68](https://github.com/autc04/Retro68) built at `~/Retro68-build`, and Python 3.

```sh
./build.sh
```

Output goes to `build/`.

## Screenshots

On a real IIci (captured on the Mac with Command-Shift-3), version 1.1.4, whose layout was a little different:

![Empty slot](screenshots/iici-empty-slot.png)
![DayStar PowerCache P31](screenshots/iici-daystar-p31.png)

On a black-and-white screen the lights are shapes (version 1.2.1, Apple card):

![Apple cache card, black and white](screenshots/iici-apple-card-bw.png)

The capacity graph (version 1.1.5): an empty slot, the DayStar P31, and the P31 on a black-and-white screen:

![Capacity graph, empty slot](screenshots/capacity-graph-empty.png)
![Capacity graph, DayStar P31](screenshots/capacity-graph-p31.png)
![Capacity graph, black and white](screenshots/capacity-graph-p31-bw.png)

Click a big light for a summary (MAME):

![Summary popup](screenshots/summary-popup.png)

About box (1.2.1, MAME):

![About box](screenshots/about-box.png)

## Icons

Every icon in IIci Cache Check is the work of **slomacuser**, who drew them for this project and gave the
panel its look. It started with one colour icon (1.1.3) and grew into a picture for each cache card
(1.1.4) and a proper control panel icon (1.1.7). slomacuser also tests new versions on a real IIci. Thank you!

**The control panel.** This icon shows in the Finder, in the About box and at startup. On a Mac that isn't a IIci
or a IIsi, the crossed-out one shows at startup and in the panel.

| ![Control panel icon](icon/png/control-panel.png) | ![Control panel icon, crossed out](icon/png/control-panel-crossed.png) |
|:---:|:---:|
| IIci Cache Check | Not a IIci or IIsi |

**The cards.** The panel shows the picture that best matches what it measured, or you can click the picture and
pick your card from the menu.

| ![Apple IIci Cache Card](icon/png/apple.png) | ![DayStar FastCache 64K](icon/png/daystar-fastcache.png) | ![Micron Xceed 128K](icon/png/micron-xceed.png) | ![ATTO Cache C1](icon/png/atto-c1.png) | ![DayStar PowerCache, dark board](icon/png/daystar-powercache-dark.png) |
|:---:|:---:|:---:|:---:|:---:|
| Apple IIci Cache Card | DayStar FastCache 64K | Micron Xceed 128K | ATTO Cache C1 | DayStar PowerCache (dark) |
| ![DayStar PowerCache, green board](icon/png/daystar-powercache-green.png) | ![Micron clone by Bolle](icon/png/micron-clone-bolle.png) | ![Technology Works 64K](icon/png/technology-works.png) | ![Technology Works 64K, newer board](icon/png/technology-works-new.png) | ![No card](icon/png/no-card.png) |
| DayStar PowerCache (green) * | Micron clone by Bolle * | Technology Works 64K * | Technology Works 64K (new) * | No card found |

![Unknown card](icon/png/unknown.png) is for a card the panel can't match.

\* Only shown when picked from the menu: no one has run the panel with the Technology Works cards, the two
PowerCache boards differ only in colour, and the clone should measure like the Micron.

**In black and white,** each icon has its own version:

![The icons in black and white](icon/png/black-and-white.png)

The original icon files are in [`icon/`](icon/); `make_icon.py` turns the newest one into the control panel's
icon resources at build time.

## Credits

All icons are by **slomacuser**: see [Icons](#icons).

The Micron XCeed notes come from **Bolle**'s schematic and GAL dumps.

The cache-size sweep follows **David Cook**'s cache-size utility and his tests of the Apple, ATTO,
DayStar and Micron cards ([68kMLA thread](https://68kmla.org/bb/threads/mac-iici-cache-card-questions.36690/page-3)),
as suggested by **zigzagjoe**. The capacity graph (1.1.5) follows the graphs David Cook posted in that
thread: read speed for each block size, next to the speed without a cache.

## License

MIT - see [LICENSE](LICENSE).
