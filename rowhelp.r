/* Row explanations (click a row). Entry 2n+1 = what row n checks,
   2n+2 = what the other answers mean (shown when not green).
   The panel adds the colour summary line at the end. Topics: see RowTopic(). Entries 23/24 explain the two big lights. */
resource 'STR#' (-4062) {
    {
        "The model and Gestalt machine ID the System reports. The full tests are for the Macintosh IIci (ID 11). On other 68030 Macs the panel times memory, and on a IIsi it can also switch the cache on and off.",
        "Not a IIci: nothing is tested, so every other row stays empty.",
        "The CPU type and its clock, measured with a timed loop. A stock IIci is a 68030 at 25 MHz. A faster clock or a 68040 suggests an accelerator in the cache slot.",
        "A faster clock or a 68040 suggests an accelerator. Its own cache takes the place of a cache card, so Apple's chip test does not apply to it.",
        "Is there a cache in the slot? Detected = reads got at least 1.20x faster with the cache on, or the capacity test measured its size. Present = hardware answers, with little or no speed-up. Not detected = none of these.",
        "Present, no speed-up: hardware answers but makes nothing faster. Reseat the card, then use Run All Tests in Advanced. Not detected: nothing answers; a completely dead card looks the same as an empty slot.",
        "Is the Mac's cache switch on? The panel turns the cache off and on with Apple's HWPriv calls and sees which RBV register bit follows (normally bit 0), then puts it back as it was.",
        "NO: the cache is switched off, e.g. by a cache control panel; turn it on. No System support: this System lacks Apple's cache calls.",
        "The same memory reads, timed with the cache on and off. Speed-up = time off / time on. A working cache gives 1.20x or more; Apple's 32K card measures about 1.9x on a IIci. 1.00x means no effect.",
        "1.00x: no difference: no card, not caching, or it ignores the switch. Under 1.20x: a small effect; test again. Accelerator cache off?: check the accelerator's own control panel.",
        "Read-only, bus-error-protected reads of Apple's data window ($52000000) and tag window ($52800000). Apple's MacTest Pro calls a card present only when both answer.",
        "No response is normal for cards without Apple's test window when the speed-up is good. Data only / Tag only: a partial answer, from a different design or a faulty card.",
        "One read-only read of $520F0000, the address DayStar's Power Central checks. It lies inside the slot's address range, so any card that answers broadly responds: it means something answered, not that it is a DayStar card.",
        "No response is normal; Apple's card doesn't answer here. It is a problem only when nothing else answered and there is no speed-up either.",
        "The cache's size, found by timing reads of blocks from 1K to 256K. The first block that reads 30% slower than 1K overflowed the cache, so the size is the block before it. Works on any direct-mapped cache.",
        "No cache seen: no step in read time was found. Over 256 KB?: there is a speed-up but no step up to the largest block tested.",
        "Writes known values to memory with the cache on and reads them back through the cache, to catch a cache that returns wrong data.",
        "Data error: the cache returned bad data, which can crash the Mac. Remove the card and test again. No cache in use: with no working cache the reads came straight from RAM, so nothing was checked.",
        "Full Test of the data chips: our patterns, then MacTest Pro's Mod-3 up, Mod-3 down and March. Runs only if both test windows answer, VM is off and the cache is confirmed off. N x B = entries x bits.",
        "FAILED: a bad chip or joint; the offset and value show where. Passed (unknown layout): works, but not Apple's 8192 x 32 layout (a dead address line looks like this). No test access: normal for third-party cards.",
        "The tag chips record which memory each cache line holds. Tested like the data chips. Apple's 32K card has 2048 tags of 21 bits (mask $FFFF8F00, the same mask MacTest uses).",
        "FAILED: a bad tag chip causes random crashes or a slow cache. Passed (unknown layout): the chips pass but not Apple's 2048 x 21 layout; a dead address line looks like this too.",
        /* 23, 24: the big lights (summaries) */
        "The top light sums up the rows below it. It passes when the cache makes reads at least 1.20x faster and returns correct data. It shows a problem only when one is confirmed: finding no cache, or an unclear result, is not a failure.",
        "The Full Test light sums up the chip test of the card's data and tag RAM. Runs only on Apple-style cards, VM off, cache confirmed off. Run All Tests starts it; Option-click to repeat it 128 times."
    }
};
