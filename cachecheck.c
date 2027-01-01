/*
 * IIci Cache Check - a System 7 control panel (cdev) for the Apple
 * Macintosh IIci Cache Card.
 *
 * Sources: Macintosh IIci Developer Notes, chapter 4 "The Cache Connector":
 *   - No presence-detect pin exists on the connector.
 *   - Cache card enable/disable/flush: HWPriv trap selectors 4/5/6.
 *   - Test address space decoded by the card itself (32-bit mode only):
 *       data memory $5200 0000 - $527F FFFF
 *       tag  memory $5280 0000 - $52FF FFFF
 *     "The organization of a particular card's data and tag memory will be
 *      determined by the card" - so this panel LEARNS the organization
 *      (implemented bits, address stride, size) instead of assuming it.
 *
 * Automatic ("Quick Check", and every time the panel opens):
 *   1. Gestalt machine type must be 11 (IIci).
 *   2. RBV status: read RBV port B ($50F2 6000), call DisableExtCache and
 *      EnableExtCache, and see which bit follows. That bit is then reported
 *      as the cache's on/off state, and the original state is restored.
 *   3. Speed: time reads over an 8 KB set with the external cache enabled
 *      and disabled.
 *   4. Pattern test of main RAM through the cache.
 *
 * On request ("Run All Tests" in Advanced = the automatic tests plus this):
 *   5. With the external cache disabled, probe the card's test addresses
 *      under a bus-error guard, then learn and pattern-test the data RAM
 *      and the tag RAM. Afterwards the cache is flushed and restored.
 *
 * Built with Retro68 (see build.sh).
 */

#include <Quickdraw.h>
#include <Dialogs.h>
#include <Events.h>
#include <Memory.h>
#include <OSUtils.h>
#include <Gestalt.h>
#include <TextUtils.h>
#include <ToolUtils.h>
#include <Icons.h>
#include <Menus.h>
#include <Timer.h>
#include <Retro68Runtime.h>

/* ---- cdev messages ---- */
enum {
    initDev = 0, hitDev = 1, closeDev = 2, nulDev = 3, updateDev = 4,
    activDev = 5, deactivDev = 6, keyEvtDev = 7, macDev = 8
};
#define cdevGenErr  (-1L)
#define cdevMemErr  0L

/* ---- local item numbers (see cachecheck.r) ---- */
enum {
    kItemTest    = 1,       /* "Run Quick Test" / "Run All Tests" / "Test x128" */
    kItemView    = 2,       /* "Advanced" / "Simple" button */
    kItemTitle   = 3,       /* top: small caption over the card's name (CardTitle) */
    kItemLight   = 4,       /* big light */
    kItemStatus  = 5,       /* verdict */
    kItemSRow    = 6,       /* 6..10  : this Mac, CPU, card, switch, speed */
    kItemSDot    = 11,      /* 11..15 */
    /* advanced part, below the simple view's bottom edge */
    kItemQHead   = 16,
    kItemQRow    = 17,      /* 17..21 : Quick Check rows */
    kItemQDot    = 22,      /* 22..26 */
    kItemFHead   = 27,
    kItemUnused  = 28,      /* was the Full Test button */
    kItemLight2  = 29,
    kItemStatus2 = 30,
    kItemFRow    = 31,      /* 31..32 */
    kItemFDot    = 33,      /* 33..34 */
    kItemFNote   = 35,      /* hint line at the bottom of Advanced */
    kItemIcon    = 36,      /* picture of the card found, top right; click = menu */
    kItemHelp    = 37,      /* "?" circle, bottom left: About box */
    kItemQRow6   = 38,      /* 6th Quick Check row (added in 1.0.1) */
    kItemQDot6   = 39,
    kItemReport  = 40,      /* "Copy Report" button (added in 1.1.2) */
    kItemQRow7   = 41,      /* 7th Quick Check row (added in 1.1.4) */
    kItemQDot7   = 42,
    kItemScroll  = 43       /* scroll bar area, Advanced on a short screen (added in 1.2.1) */
};
#define kSRows 5
#define kSimpleBottom 168           /* window bottom, simple view */
#define kAdvBottom    394           /* window bottom, advanced view (= 'nrct') */
#define kPanelRight   428           /* window right edge: 'nrct' less the Finder's 2-pixel frame */
#define kPaneTop      172           /* the part of Advanced below the buttons, which can scroll */
#define kItemRight    425           /* right edge of the rows... */
#define kItemRightBar 409           /* ...and beside the scroll bar */
#ifndef kStartAdvanced              /* emulator test builds can open in Advanced */
#define kStartAdvanced 0
#endif
#define kQRows 7
#define kFRows 2

/* ---- overall verdicts ---- */
enum {
    kNotTested = 0, kWorking, kNotDetected, kInconclusive, kDataError,
    kNotIIci, kNoMemory, kCardMissing, kCardBad, kCardNoSpeed, kAccelerator,
    kSlotNoRAM,
    kTimingOnly,    /* a 68030 Mac that isn't a IIci: only its own memory was timed */
    kLockedOff      /* cache kept off until restart after a failed flush */
};

/* ---- card RAM test results ---- */
enum {
    kCardNotRun = 0, kCardBusError, kCardFloat, kCardPass, kCardDataFail,
    kCardTagFail, kCardTagNone, kCardSkippedVM,
    kCardDataBits,      /* data RAM doesn't hold all 32 bits (stuck/missing bit) */
    kCardTagGap,        /* tag RAM's working bits have a hole (stuck bit) */
    kCardNoVMInfo,      /* couldn't confirm VM is off: not run */
    kCardNoCacheOff,    /* cache didn't confirm it switched off: not run */
    kCardNoLock,        /* restart lock couldn't be set up: not run */
    kCardPassTagUnknown,/* all chips pass, but the layout isn't Apple's 32K card's */
    kCardNoInterface    /* data and tag windows didn't both answer: not run */
};
#define kDataMaskExpected 0xFFFFFFFFUL  /* the cache data path is 32 bits wide */
/* Apple IIci Cache Card (32 KB), measured on a real card 2026-11-28:
   8192 x 32-bit data, 2048 x 21-bit tags = 16-byte lines. Address bits
   4-14 pick the line, so the tag holds address bits 15-31 (tag bits 12-14
   don't exist); tag bits 8-11 are status bits, most likely one valid bit
   per longword of the line. Full Test passed green on a real card. */
#define kApple32KSpan    (32L * 1024)
#define kApple32KTagMask 0xFFFF8F00UL
#define kApple32KDStride 4              /* 8192 data entries x 32 bits */
#define kApple32KTStride 16             /* 2048 tags, one per 16-byte line */

#define kSmallBytes      (8L * 1024)
#define kStride          16L
#define kReadsPerTest    (512L * 1024)
#define kRepeats         3
#define kWorkingRatio    120      /* off/on time x100 >= 1.20 : working */
#define kAbsentRatio     108      /* <  1.08 : no effect                */

#define gestaltMacIIciType 11
#define gestaltMacIIsiType 18

/* CPU clock check: a stock IIci is 25 MHz. A faster CPU means an
   accelerator in the cache slot (e.g. DayStar PowerCache), whose cache is
   not an Apple-style card, so the cache tests don't apply. */
#define kClockShort      625L       /* loop passes: 1 ms at 25 MHz */
#define kClockLong       3125L      /* 5 ms */
#define kClockRuns       40
#define kCyclesPerIter   40L        /* 16 x ADD.L Dn,Dn + SUBQ + BNE, i-cache */
#ifndef kAccelMHz10                 /* overridable for emulator test builds */
#define kAccelMHz10      295L       /* >= 29.5 MHz : accelerator */
#endif
#define kRBVPortB32 ((volatile unsigned char *)0x50F26000)   /* 32-bit map */
#define kRBVPortB24 ((volatile unsigned char *)0x00F26000)   /* 24-bit map */
#define kCardData   ((volatile unsigned long *)0x52000000)
#define kSlotProbe  ((volatile unsigned char *)0x520F0000)  /* DayStar's probe */
#define kTT1Card    0x52008607UL  /* $52xxxxxx transparent, cache-inhibited, any FC */

enum { kSlotUnknown = 0, kSlotResponds, kSlotEmpty };
#define kCardTag    ((volatile unsigned long *)0x52800000)
#define kMaxSpan    (1024L * 1024)    /* explore up to 1 MB of each aperture */

/* sizeKB when the sweep gave no size */
#define kNoStep      (-1)       /* every block read about as fast: no cache seen */
#define kStepUnclear (-2)       /* slower reads, but no clean step */

/* How far the IIsi's cache on/off test got (siTest) */
enum { kSiNotRun = 0, kSiVM, kSiNoCalls, kSiNoReg, kSiStaysOff, kSiNoMove,
       kSiNotBack, kSiOn, kSiDone,
       kSiNotAsked };           /* only timed so far: Run Quick Test does the rest */

/* HWPriv selectors (IIci Developer Notes, table 4-2) */
#define kEnableExtCache  4
#define kDisableExtCache 5
#define kFlushExtCache   6

typedef struct {
    short state, pending, cardPending;
    short advanced;         /* 0 = simple view, 1 = details */
    short upBy, upTop;      /* Advanced moved the window up this far, to this height (SetView) */
    ControlHandle bar;      /* scroll bar: only in Advanced, when the screen is too short for it */
    short scrolled;         /* how far the part below the buttons is scrolled, in rows */
    long  machType;
    unsigned char machName[64];   /* from the System's model-name list */
    long  mhz10;            /* measured CPU clock x10 */
    short stock10;          /* this model's own clock x10, 0 = not known */
    short accel;            /* faster than a stock IIci */
    short is030;            /* Gestalt 'proc' says 68030 */
    short slot;             /* kSlot* : read-only probe of $520F0000 */
    short dataSlot;         /* kSlot* : read-only probe of $52000000, Apple's
                               data window */
    short tagSlot;          /* kSlot* : read-only probe of $52800000, the tag
                               window. MacTest Pro calls a card present only when
                               BOTH windows answer. */
    short userMode;         /* VM on (or unknown): programs run in user mode,
                               so no privileged instructions at all */

    /* RBV */
    short rbvRead;          /* port B could be read */
    short rbvBit;           /* -1 = no bit followed enable/disable */
    short extWasOn;         /* 1 on, 0 off, -1 unknown */
    short hwSupport;        /* System has HWPriv cache routines (not -502) */
    unsigned char rbvOn, rbvOff;

    /* IIsi only: see StartIIsi */
    short siTest;           /* kSi* */
    short siFlush, siOff, siOn;     /* what the three HWPriv calls returned */
    short siCalls;          /* how many were made: 1 flush, 2 + enable, 3 + disable */
    unsigned char rbvBefore, rbvAfter;
    short siAsked;          /* Run Quick Test was clicked: the cache may be switched */
    short siFound;          /* the cache before the test, by timing: 1 on, 0 off, -1 unknown */
    long  siFoundUs;        /* the 8K reads timed before anything was switched */
    short siBack;           /* calls made to put the cache back: 1 flush, 2 + enable */
    short siBackFlush, siBackOn;    /* what they returned */

    /* speed + main RAM */
    long  ratio100, onUs, offUs;
    short mainOK;

    /* cache size by timing (zigzagjoe's suggestion, 68kMLA 2026-11-29,
       after David Cook's cache-size utility and tests) */
    short sizeKB;           /* 0 = not measured, kNoStep, kStepUnclear, else KB */
    short sweepMaxKB;       /* largest block timed */
    short sweepN;           /* blocks timed: 1K, 2K, ... (for the report) */
    unsigned long sweepUs[9];   /* best time per block, microseconds */
    unsigned long sweepOffUs;   /* the same reads with the cache off; 0 = not timed */

    /* card RAM test */
    short card;
    unsigned long dMask, tMask;
    long  dStride, dSpan, tStride, tSpan;
    long  failOff;
    unsigned long failGot, failWant;
    short failTest;         /* kTest* : which chip test found the fault */
    short cacheLeftOff;     /* flush failed after the chip test: cache kept OFF */
    short offResult;        /* DisableExtCache's D0 before the chip test */
    short offRBV;           /* RBV port B read after it (-1 = not read) */
    short hintCut;          /* the chip test can't run here: the Option hint was taken off */
    short extended;         /* Option-click Run All Tests: repeat the chip tests */
    short passesDone;       /* chip-test passes completed (1 normally) */
    short failPass;         /* pass that failed (0 = none) */
    long extEnd;            /* when the last extended run ended, in ticks (0 = none) */
    short extStopped;       /* extended run stopped by a click */
    short optShown;         /* the Run button's title: 0 quick, 1 all, 2 x128 */
    short pick;             /* card named by the owner: 0 = automatic, else an
                               index into kPicks. Never saved, never tested on. */
} CacheState, **CacheStateH;

static void MacLine(CacheState *c, Str255 s, short width);
static void DrawVerdict(DialogPtr d, short numItems, short item, Str255 s);
static void DrawLights(DialogPtr d, short numItems, CacheStateH h);
static Boolean IgnoresSwitch(CacheState *c);

/* Timing only: on any other 68030 Mac the panel times reads of its own
   memory. The probes and the chip test are for the IIci: its addresses mean
   something else (or nothing) on another Mac. The IIsi also gets a cache
   on/off test through Apple's documented calls (StartIIsi) and the probes. */
static Boolean TimingOnly(CacheState *c) { return c->state == kTimingOnly; }
static Boolean IIsi(CacheState *c)       { return c->machType == gestaltMacIIsiType; }
static Boolean SiTimed(CacheState *c)    { return TimingOnly(c) && c->siTest == kSiDone; }

/* ------------------------------------------------------------------ */
/* low-level helpers                                                    */

/* long ProtectedCall(long (*fn)(void *), void *arg)
 * Calls fn(arg) with interrupts masked and a temporary bus-error handler.
 * Returns fn's result (must be >= 0), or -1 if a bus error occurred, in
 * which case the stack and registers are unwound to the call point.
 * All addressing is PC-relative so no relocation is needed. */
extern long ProtectedCall(long (*fn)(void *), void *arg);
asm(
"    .text\n"
"    .even\n"
"    .globl ProtectedCall\n"
"ProtectedCall:\n"
"    movem.l %d2-%d7/%a2-%a6,-(%sp)\n"   /* 44 bytes */
"    move.l  48(%sp),%a0\n"               /* fn  */
"    move.l  52(%sp),%d1\n"               /* arg */
"    lea     pcSR(%pc),%a1\n"
"    move.w  %sr,(%a1)\n"
"    ori.w   #0x0700,%sr\n"
"    movec   %vbr,%a5\n"
"    lea     pcOld(%pc),%a1\n"
"    move.l  8(%a5),(%a1)\n"
"    lea     pcHandler(%pc),%a1\n"
"    move.l  %a1,8(%a5)\n"
"    lea     pcSP(%pc),%a1\n"
"    move.l  %sp,(%a1)\n"
"    move.l  %d1,-(%sp)\n"
"    jsr     (%a0)\n"
"    addq.l  #4,%sp\n"
"pcDone:\n"
"    movec   %vbr,%a5\n"
"    move.l  pcOld(%pc),8(%a5)\n"
"    move.w  pcSR(%pc),%sr\n"
"    movem.l (%sp)+,%d2-%d7/%a2-%a6\n"
"    rts\n"
"pcHandler:\n"                           /* bus error: drop the frame */
"    move.l  pcSP(%pc),%sp\n"
"    moveq   #-1,%d0\n"
"    bra.s   pcDone\n"
"    .even\n"
"pcSP:  .long 0\n"
"pcOld: .long 0\n"
"pcSR:  .word 0\n"
"    .even\n"
);

static unsigned short IntsOff(void)
{
    unsigned short sr;
    asm volatile("move.w %%sr,%0\n\tori.w #0x0700,%%sr" : "=d"(sr) : : "cc", "memory");
    return sr;
}

static void IntsRestore(unsigned short sr)
{
    asm volatile("move.w %0,%%sr" : : "d"(sr) : "cc", "memory");
}

static unsigned long GetSetCACR(unsigned long v)
{
    unsigned long old;
    asm volatile("movec %%cacr,%0\n\tmovec %1,%%cacr" : "=&d"(old) : "d"(v) : "memory");
    return old;
}

/* HWPriv with the result code: -502 (hwParamErr) means the System has
   no routine for that selector - DayStar's FastCache panel uses exactly
   this (a FlushExtCache call) to decide whether cache control exists. */
/* Restart lock. After a failed post-test flush the cache may hold junk tags,
   so it must stay off until restart - even if the panel is closed and
   reopened. The lock is a Gestalt selector whose function lives in the
   system heap (so it vanishes at restart). Its response is the address of a
   flag word in the same block: 0 = armed/open, 1 = cache locked off.
   It is ARMED and verified before anything is written to the card, so
   locking it afterwards is a single store that cannot fail. */
#define kLockSelector 'CCg1'

static volatile long *LockFlag(void)
{
    long r;
    if (Gestalt(kLockSelector, &r) != noErr) return 0;
    if (r < 0x1000 || (r & 1)) return 0;                /* not ours / not sane */
    return (volatile long *)r;
}

static Boolean CacheLocked(void)
{
    volatile long *f = LockFlag();
    return f && *f == 1;
}

/* Create the lock (open) if needed and check it reads back. */
static Boolean ArmLock(void)
{
    /* pascal OSErr fn(OSType sel, long *resp): *resp = &flag; return noErr */
    static const unsigned short code[] = {
        0x43FA, 0x0010,             /* lea     flag(pc),a1  (flag at +18)  */
        0x206F, 0x0004,             /* movea.l 4(sp),a0     ; response ptr */
        0x2089,                     /* move.l  a1,(a0)                     */
        0x205F,                     /* movea.l (sp)+,a0     ; return addr  */
        0x508F,                     /* addq.l  #8,sp        ; pop params   */
        0x4257,                     /* clr.w   (sp)         ; noErr        */
        0x4ED0,                     /* jmp     (a0)                        */
        0x0000, 0x0000              /* flag: 0 = open, 1 = locked          */
    };
    Ptr fn;

#ifdef FAKE_NO_LOCK                 /* emulator test builds only */
    return false;
#endif
    if (LockFlag()) return true;
    fn = NewPtrSys(sizeof(code));
    if (!fn) return false;
    BlockMove(code, fn, sizeof(code));
    FlushCodeCache();
    {   /* _NewGestalt is trap $A3AD (D0 = selector, A0 = function). The
           Retro68 header maps NewGestalt to $A1AD, which is plain Gestalt. */
        register long d0 asm("d0") = kLockSelector;
        register long a0 asm("a0") = (long)fn;
        asm volatile(".short 0xA3AD" : "+d"(d0), "+a"(a0) : : "d1", "d2", "a1", "cc", "memory");
        if ((short)d0 != noErr) { DisposePtr(fn); return false; }
    }
    {
        volatile long *f = LockFlag();
        return f == (volatile long *)(fn + 18) && *f == 0;
    }
}

/* Close the lock (only ever called after ArmLock succeeded). */
static void LockCacheOff(void)
{
    volatile long *f = LockFlag();
    if (f) *f = 1;
}

static short __attribute__((noinline)) ExtCacheRaw(short selector)
{
    register long d0 asm("d0") = selector;
    register long a0 asm("a0") = 0;
    asm volatile(".short 0xA198" : "+d"(d0), "+a"(a0) : : "d1", "d2", "a1", "cc", "memory");
    return (short)d0;
}

/* The lock check must come before D0 is loaded: it is a function call, and
   overwrites D0 (EnableExtCache then went out with a wrong selector). */
static short ExtCacheResult(short selector)
{
    if (selector == 4 /* EnableExtCache */ && CacheLocked()) return -1;
    return ExtCacheRaw(selector);
}

static void ExtCache(short selector)
{
#ifndef SKIP_HWPRIV                 /* emulator bisect builds only */
    if (selector == 4 /* EnableExtCache */ && CacheLocked()) return;
    HWPriv(selector, 0);
#else
    (void)selector;
#endif
}

/* _Microseconds (System 7): hi in A0, lo in D0. */
static unsigned long MicrosLo(void)
{
    register unsigned long lo asm("d0");
    asm volatile(".short 0xA193" : "=d"(lo) : : "d1", "d2", "a0", "a1", "cc");
    return lo;
}

/* 68030 transparent translation register 1. Mapping $52xxxxxx through
   TT1 (as DayStar's Power Central does) reaches the cache slot's address
   space without SwapMMUMode, so it works in 24-bit mode too. */
static unsigned long GetTT1(void)
{
    unsigned long v;
    asm volatile("pmove %%tt1,%0" : "=m"(v) : : "memory");
    return v;
}

static void SetTT1(unsigned long v)
{
    asm volatile("pmove %0,%%tt1" : : "m"(v) : "memory");
}

/* Run fn with $52xxxxxx mapped through TT1, interrupts off, under the
   bus-error guard. TT1 is restored even after a bus error. 68030 only. */
static long Run52(long (*fn)(void *), void *arg)
{
    unsigned short sr = IntsOff();
    unsigned long old = GetTT1();
    long r;
    SetTT1(kTT1Card);
    r = ProtectedCall(fn, arg);
    SetTT1(old);
    IntsRestore(sr);
    return r;
}

static long SlotProbeFn(void *p)
{
    (void)p;
    (void)*kSlotProbe;
    return 0;
}

/* Apple's documented data SRAM window (IIci Developer Notes ch. 4). Only
   whether the bus cycle completes matters; the value read is arbitrary. */
static long DataProbeFn(void *p)
{
    (void)p;
    (void)*kCardData;
    return 0;
}

/* The tag SRAM window. MacTest Pro's IIciCacheCardIsThere() reads both
   $52000000 and $52800000 and needs both to answer. */
static long TagProbeFn(void *p)
{
    (void)p;
    (void)*kCardTag;
    return 0;
}

/* Time n passes of a register-only loop (runs from the 68030
   instruction cache, no data accesses). Returns elapsed microseconds.
   Timed with a Time Manager task, not _Microseconds: in System 7.1
   _Microseconds jumps by up to 0.25 ms either way, so short timings came
   out wrong (a 25 MHz IIci read 24, David Cook, 1.1.3). The task's own time
   left has steps of about 20 us on 7.1 and 7.5.5, and no jumps. */
#define kClockTask 1000000L         /* 1 s: far longer than any run */
static unsigned long ClockLoop(long n)
{
    TMTask task;
    task.qLink = 0; task.qType = 0;
    task.tmAddr = 0;                /* nothing to call */
    task.tmCount = 0; task.tmWakeUp = 0; task.tmReserved = 0;
    InsTime((QElemPtr)&task);
    PrimeTime((QElemPtr)&task, -kClockTask);    /* negative = microseconds */
    asm volatile(
        "1:\n\t"
        "add.l %%d1,%%d2\n\tadd.l %%d1,%%d2\n\tadd.l %%d1,%%d2\n\tadd.l %%d1,%%d2\n\t"
        "add.l %%d1,%%d2\n\tadd.l %%d1,%%d2\n\tadd.l %%d1,%%d2\n\tadd.l %%d1,%%d2\n\t"
        "add.l %%d1,%%d2\n\tadd.l %%d1,%%d2\n\tadd.l %%d1,%%d2\n\tadd.l %%d1,%%d2\n\t"
        "add.l %%d1,%%d2\n\tadd.l %%d1,%%d2\n\tadd.l %%d1,%%d2\n\tadd.l %%d1,%%d2\n\t"
        "subq.l #1,%0\n\t"
        "bne.s 1b"
        : "+d"(n) : : "d1", "d2", "cc");
    RmvTime((QElemPtr)&task);       /* tmCount = -(microseconds left) */
    return (unsigned long)(kClockTask + task.tmCount);
}

/* Fastest of several runs: an interrupt can only make a run slower. */
static unsigned long BestClock(long n)
{
    unsigned long best = 0xFFFFFFFFUL, t;
    short r;
    for (r = 0; r < kClockRuns; r++) {
        t = ClockLoop(n);
        if (t < best) best = t;
    }
    return best;
}

/* CPU clock in MHz x10. A short and a long loop are timed and only the
   difference is used, which cancels the Time Manager's own call time. Runs
   are short (1 and 5 ms at 25 MHz) so that, of 40, some always fall between
   the interrupts (60 Hz tick, built-in video, a NuBus video card). */
static long ClockMHz10(long shortN, long longN)
{
    unsigned long t1, t2;
    ClockLoop(shortN);                          /* load the i-cache */
    t1 = BestClock(shortN);
    t2 = BestClock(longN);
    if (t2 <= t1) return 0;
    return (long)((kCyclesPerIter * (longN - shortN) * 10UL + (t2 - t1) / 2)
                  / (t2 - t1));
}

static long MeasureMHz10(void)
{
    long m = ClockMHz10(kClockShort, kClockLong);
    /* a faster CPU finishes sooner: use longer loops for the same precision */
    if (m >= 370) m = ClockMHz10(kClockShort * 2, kClockLong * 2);
    return m;
}


/* ------------------------------------------------------------------ */
/* string helpers                                                       */

static void PSetC(Str255 d, const char *s)
{
    unsigned char n = 0;
    while (*s && n < 255) d[++n] = (unsigned char)*s++;
    d[0] = n;
}

static void PCatC(Str255 d, const char *s)
{
    unsigned char n = d[0];
    while (*s && n < 255) d[++n] = (unsigned char)*s++;
    d[0] = n;
}

static void PCatNum(Str255 d, long v)
{
    Str255 t;
    unsigned char n = d[0], i;
    NumToString(v, t);
    for (i = 1; i <= t[0] && n < 255; i++) d[++n] = t[i];
    d[0] = n;
}

static void PCatFixed2(Str255 d, long v)
{
    long frac = v % 100;
    PCatNum(d, v / 100);
    PCatC(d, ".");
    if (frac < 10) PCatC(d, "0");
    PCatNum(d, frac);
}

static void PCatHex(Str255 d, unsigned long v, short digits)
{
    char buf[12];
    short i;
    for (i = digits - 1; i >= 0; i--) {
        buf[i] = "0123456789ABCDEF"[v & 15];
        v >>= 4;
    }
    buf[digits] = 0;
    PCatC(d, "$");
    PCatC(d, buf);
}

static short BitCount(unsigned long v)
{
    short n = 0;
    while (v) { n += (short)(v & 1); v >>= 1; }
    return n;
}

/* ------------------------------------------------------------------ */
/* RBV status                                                           */

/* Read RBV port B in whatever addressing mode is current - never switch
   modes for this, because with Virtual Memory on (24-bit) a mode switch
   unmaps the running code. Guarded against bus errors. */
static long ReadRBVFn(void *p)
{
    *(unsigned char *)p = (*(volatile Byte *)0x0CB2) ? *kRBVPortB32 : *kRBVPortB24;
    return 0;
}

static long ReadRBV(unsigned char *v)
{
    unsigned short sr = IntsOff();
    long r = ProtectedCall(ReadRBVFn, v);
    IntsRestore(sr);
    return r;
}

static void CheckRBV(CacheStateH h)
{
    unsigned char a = 0, off = 0, on = 0, diff;
    short bit;

    (*h)->rbvRead = 0;
    (*h)->rbvBit = -1;
    (*h)->extWasOn = -1;
    (*h)->hwSupport = 1;
#ifdef SKIP_RBV                     /* emulator bisect builds only */
    return;
#endif

    /* Does the System implement the cache calls at all? (flush is harmless) */
    if (ExtCacheResult(kFlushExtCache) == -502) {
        (*h)->hwSupport = 0;
        return;
    }

    if ((*h)->userMode) {
        /* can't read the RBV (needs the bus-error guard): switch state
           unknown; the timing below turns it off and back ON */
        return;
    }
    if (ReadRBV(&a) < 0) return;
    (*h)->rbvRead = 1;

    ExtCache(kDisableExtCache);
    ReadRBV(&off);
    ExtCache(kFlushExtCache);
    ExtCache(kEnableExtCache);
    ReadRBV(&on);

    (*h)->rbvOn = on;
    (*h)->rbvOff = off;
    diff = (unsigned char)(on ^ off);
    for (bit = 0; bit < 8; bit++)
        if (diff & (1 << bit)) break;

    if (bit < 8) {
        (*h)->rbvBit = bit;
        (*h)->extWasOn = ((a ^ on) & (1 << bit)) ? 0 : 1;
        if (!(*h)->extWasOn) ExtCache(kDisableExtCache);   /* put it back */
    }
    else {
        /* No bit moved (e.g. an emulator): fall back to the documented bit.
           RBV port B bit 0 = vCDis, 1 = cache card disabled (Guide to the
           Macintosh Family Hardware p.174; Linux VIA2B_vCDis, NetBSD
           DB2O_vCDis). Left enabled, the system default. */
        (*h)->rbvBit = -2;
        (*h)->extWasOn = (a & 0x01) ? 0 : 1;
        if (!(*h)->extWasOn) ExtCache(kDisableExtCache);   /* put it back */
    }
}

/* ------------------------------------------------------------------ */
/* speed + main RAM                                                     */

static unsigned long TimeReads(volatile long *buf, long bytes, long reads)
{
    long linesPerPass = bytes / kStride;
    long passes = reads / linesPerPass;
    unsigned long t0, t1;
    long p;

    t0 = MicrosLo();
    for (p = 0; p < passes; p++) {
        volatile long *q = buf;
        long i;
        for (i = linesPerPass >> 3; i; i--) {
            (void)q[0];  (void)q[4];  (void)q[8];  (void)q[12];
            (void)q[16]; (void)q[20]; (void)q[24]; (void)q[28];
            q += 32;
        }
    }
    t1 = MicrosLo();
    return t1 - t0;
}

static unsigned long BestOf(volatile long *buf)
{
    unsigned long best = 0xFFFFFFFFUL, t;
    short r;
    TimeReads(buf, kSmallBytes, kSmallBytes / kStride);     /* warm up */
    for (r = 0; r < kRepeats; r++) {
        t = TimeReads(buf, kSmallBytes, kReadsPerTest);
        if (t < best) best = t;
    }
    return best;
}

/* Cache size by timing: read blocks of 1K, 2K, 4K ... with the external
   cache on. A block that fits stays in the cache and reads fast; the first
   block twice the cache's size thrashes a direct-mapped cache, so every read
   misses and the time per read jumps. A contiguous block no bigger than a
   direct-mapped cache never collides with itself, so no alignment is needed.
   The 68030's own data cache is 256 bytes, below the smallest block. */
#define kSweepReads   (128L * 1024)
#ifndef kSweepMaxKB               /* overridable for emulator test builds */
#define kSweepMaxKB   256
#endif
#define kSweepMinKB   64          /* smallest buffer worth sweeping */
#define kStepPct      130         /* >= 30% slower per read = past the cache */
#define kFlatPct      115         /* every block within 15% of 1K = no step at all */
#define kSweepRuns    3

/* The sweep's memory. It is kept until the cache is off, so the graph's
   baseline is timed in the very same RAM (bank A shares its time with the
   built-in video, so another block could read faster or slower). */
typedef struct { Ptr p; Handle th; long maxKB; } SweepBuf;

static void SweepAlloc(SweepBuf *b)
{
    OSErr err;
    b->p = 0;
    b->th = 0;
    for (b->maxKB = kSweepMaxKB; b->maxKB >= kSweepMinKB; b->maxKB >>= 1) {
        b->p = NewPtr(b->maxKB * 1024L);
        if (b->p) return;
        b->th = TempNewHandle(b->maxKB * 1024L, &err);  /* System 7 temporary memory */
        if (b->th && err == noErr) { HLock(b->th); b->p = *b->th; return; }
        b->th = 0;
    }
}

static void SweepFree(SweepBuf *b)
{
    if (b->th) DisposeHandle(b->th);
    else if (b->p) DisposePtr(b->p);
    b->p = 0;
    b->th = 0;
}

/* Never inlined or cloned: the compiler made a faster copy of the loop for the
   fixed-size baseline, 3% off the sweep it is compared with. */
static unsigned long __attribute__((noinline, noclone)) SweepTime(Ptr p, long kb)
{
    unsigned long best = 0xFFFFFFFFUL, t;
    short r;
    TimeReads((volatile long *)p, kb * 1024L, kb * 1024L / kStride);  /* load it */
    for (r = 0; r < kSweepRuns; r++) {
        t = TimeReads((volatile long *)p, kb * 1024L, kSweepReads);
        if (t < best) best = t;
    }
    return best;
}

/* Read the size off the block times. The last block that fits comes just before
   the first slow one, and every bigger block must be slow too: a lone slow
   block is a disturbed measurement, not a cache's edge. Reads somewhat slower
   but never 30% slower are no clean step either. */
static short FindSize(const unsigned long *us, short n)
{
    short i, step = 0;
    Boolean flat = true;

    for (i = 1; i < n; i++) {
        Boolean slow = us[i] * 100UL >= us[0] * (unsigned long)kStepPct;
        if (us[i] * 100UL > us[0] * (unsigned long)kFlatPct) flat = false;
        if (slow && !step) step = i;
        if (!slow && step) return kStepUnclear;
    }
    if (step) return (short)(1 << (step - 1));
    return flat ? kNoStep : kStepUnclear;
}

/* Interrupts only ever make a run slower, so each block keeps its best time.
   If the result is unclear, or rests on the biggest block alone (nothing
   bigger to confirm it), every block is timed once more. */
static void SizeSweep(CacheStateH h, SweepBuf *b)
{
    unsigned long us[9], t;
    short n = 0, i, round, size = 0;

    if (!b->p) return;
    while (n < 9 && (1L << n) <= b->maxKB) n++;

    for (round = 0; round < 2; round++) {
        for (i = 0; i < n; i++) {
            t = SweepTime(b->p, 1L << i);
            if (!round || t < us[i]) us[i] = t;
        }
        size = FindSize(us, n);
        if (size != kStepUnclear && size != (short)(1 << (n - 2))) break;
    }
    for (i = 0; i < n; i++) (*h)->sweepUs[i] = us[i];
    (*h)->sweepN = n;
    (*h)->sweepMaxKB = (short)b->maxKB;
    (*h)->sizeKB = size;
}

static Boolean MainRAMTest(volatile long *buf, long bytes)
{
    long n = bytes / 4, i, pass;
    for (pass = 0; pass < 2; pass++) {
        for (i = 0; i < n; i++) {
            long v = (long)(0xA5C30F96UL ^ (unsigned long)(i * 0x9E3779B1UL));
            buf[i] = pass ? ~v : v;
        }
        for (i = 0; i < n; i++) {
            long v = (long)(0xA5C30F96UL ^ (unsigned long)(i * 0x9E3779B1UL));
            if (pass) v = ~v;
            if (buf[i] != v || buf[i] != v) return false;
        }
    }
    return true;
}

/* ------------------------------------------------------------------ */
/* card RAM test (runs in 32-bit mode, interrupts off, bus-error guard) */

typedef struct {
    short result;
    unsigned long dMask, tMask;
    long dStride, dSpan, tStride, tSpan;
    long failOff;
    unsigned long failGot, failWant;
    short failTest;
    short step;                 /* extended test: which step of the pass */
} CardTest;

#define AT(base, off) (*(volatile unsigned long *)((volatile char *)(base) + (off)))

/* Which bits of the longword at base hold what is written? 'other' is
   written in between so a floating bus can't echo the value back. */
static unsigned long LearnMask(volatile unsigned long *base, volatile unsigned long *other)
{
    unsigned long r1, r2;
    base[0] = 0xFFFFFFFFUL; other[0] = 0;            r1 = base[0];
    base[0] = 0;            other[0] = 0xFFFFFFFFUL; r2 = base[0];
    return r1 & ~r2;
}

/* Learn the address stride (smallest offset that is a separate location)
   and the span (offset where the addresses wrap back onto entry 0). */
static void LearnLayout(volatile unsigned long *base, volatile unsigned long *other,
                        unsigned long mask, long *stride, long *span)
{
    unsigned long v = 0xA5C35A3CUL & mask, w = ~v & mask;
    long s;
    if (v == 0) { v = mask; w = 0; }
    *stride = 0;
    *span = kMaxSpan;
    for (s = 4; s <= kMaxSpan; s <<= 1) {
        Boolean alias;
        base[0] = v;
        AT(base, s) = w;
        other[0] = ~v;
        alias = (base[0] & mask) != v;
        if (!*stride) {
            if (!alias) *stride = s;
        } else if (alias) {
            *span = s;
            break;
        }
    }
}

/* Which chip test found a fault (shown in the FAILED row). */
enum { kTestPattern = 0, kTestMod3Up, kTestMod3Down, kTestMarch };

static Boolean Mismatch(CardTest *t, short test, long off, unsigned long got,
                        unsigned long want)
{
    t->failTest = test;
    t->failOff = off;
    t->failGot = got;
    t->failWant = want;
    return false;
}

/* Pattern test, patterns from..to-1 of 6; returns false and fills failOff/got/want on a mismatch. */
static Boolean PatternTest(volatile unsigned long *base, long stride, long span,
                           unsigned long mask, CardTest *t, short from, short to)
{
    static const unsigned long pats[4] = {
        0x00000000UL, 0xFFFFFFFFUL, 0xAAAAAAAAUL, 0x55555555UL };
    long n = span / stride, i;
    short p;

    for (p = from; p < to; p++) {
        for (i = 0; i < n; i++) {
            unsigned long v = p < 4 ? pats[p]
                            : (0x5A5AA5A5UL ^ (unsigned long)(i * 0x9E3779B1UL));
            if (p == 5) v = ~v;
            AT(base, i * stride) = v & mask;
        }
        for (i = 0; i < n; i++) {
            unsigned long v = p < 4 ? pats[p]
                            : (0x5A5AA5A5UL ^ (unsigned long)(i * 0x9E3779B1UL));
            unsigned long got;
            if (p == 5) v = ~v;
            v &= mask;
            got = AT(base, i * stride) & mask;
            if (got != v) return Mismatch(t, kTestPattern, i * stride, got, v);
        }
    }
    return true;
}

/* Mod-3 test, as Apple's MacTest Pro runs on the IIci cache card (through
   the ROM's memory tests): every third cell holds the same value of the
   three-step pattern below, so each cell differs from both neighbours. All
   three phases are written and checked, bottom-up or top-down (here: from..to-1). */
static Boolean Mod3Test(volatile unsigned long *base, long stride, long span,
                        unsigned long mask, CardTest *t, Boolean down, short from, short to)
{
    static const unsigned long pat[3] = {
        0x6DB6DB6DUL, 0xB6DB6DB6UL, 0xDB6DB6DBUL };
    long n = span / stride, k;
    short ph;

    /* r = (i + ph) % 3, kept by counting (no divide per cell: this runs
       with interrupts off) */
    for (ph = from; ph < to; ph++) {
        short r0 = (short)((down ? (n - 1) % 3 : 0) + ph) % 3, r, pass;
        for (pass = 0; pass < 2; pass++) {
            r = r0;
            for (k = 0; k < n; k++) {
                long off = (down ? n - 1 - k : k) * stride;
                unsigned long want = pat[r] & mask;
                if (pass == 0) {
                    AT(base, off) = want;
                } else {
                    unsigned long got = AT(base, off) & mask;
                    if (got != want)
                        return Mismatch(t, down ? kTestMod3Down : kTestMod3Up, off, got, want);
                }
                if (down) r = r ? r - 1 : 2; else r = r < 2 ? r + 1 : 0;
            }
        }
    }
    return true;
}

/* March test (the ROM test MacTest Pro uses on the tag RAM, and on the
   data RAM too): w0 up; r0 w1 up; r1 w0 up; r0 w1 down; r1 w0 down; r0 up.
   Catches cells that disturb a neighbour and address decoding faults. */
static Boolean MarchTest(volatile unsigned long *base, long stride, long span,
                         unsigned long mask, CardTest *t)
{
    static const signed char dir[5] = { 1, 1, -1, -1, 1 };   /* passes 1..5 */
    long n = span / stride, k;
    short pass;

    for (k = 0; k < n; k++) AT(base, k * stride) = 0;
    for (pass = 0; pass < 5; pass++) {
        unsigned long want = (pass & 1) ? mask : 0;     /* 0, 1s, 0, 1s, 0 */
        for (k = 0; k < n; k++) {
            long i = dir[pass] > 0 ? k : n - 1 - k;
            unsigned long got = AT(base, i * stride) & mask;
            if (got != want) return Mismatch(t, kTestMarch, i * stride, got, want);
            if (pass < 4) AT(base, i * stride) = ~want & mask;
        }
    }
    return true;
}

/* Everything MacTest Pro runs, after our own pattern test. One pass each:
   MacTest repeats them 128 times, which here would keep interrupts off for
   seconds. */
static Boolean ChipTests(volatile unsigned long *base, long stride, long span,
                         unsigned long mask, CardTest *t)
{
    return PatternTest(base, stride, span, mask, t, 0, 6) &&
           Mod3Test(base, stride, span, mask, t, false, 0, 3) &&
           Mod3Test(base, stride, span, mask, t, true, 0, 3) &&
           MarchTest(base, stride, span, mask, t);
}

static long CardTestFn(void *p)
{
    CardTest *t = (CardTest *)p;
    volatile unsigned long *d = kCardData, *g = kCardTag;

    (void)d[0];     /* first touch: a bus error here means nothing answered */

    t->dMask = LearnMask(d, g);
    if (t->dMask == 0) { t->result = kCardFloat; return 0; }
    /* A stuck bit would drop out of the learned mask and then never be
       tested, so the data RAM must hold all 32 bits before anything passes. */
    if (t->dMask != kDataMaskExpected) { t->result = kCardDataBits; return 0; }

    LearnLayout(d, g, t->dMask, &t->dStride, &t->dSpan);
    if (t->dStride == 0) { t->result = kCardFloat; return 0; }

    if (!ChipTests(d, t->dStride, t->dSpan, t->dMask, t)) {
        t->result = kCardDataFail; return 0;
    }

    (void)g[0];
    t->tMask = LearnMask(g, d);
    if (t->tMask == 0) { t->result = kCardTagNone; return 0; }
    /* A direct-mapped cache of dSpan bytes indexes lines with the address
       bits below dSpan, so its tag stores only the address bits from
       log2(dSpan) up (bits below that are status bits, e.g. valid bits).
       The address part must start exactly there and be one unbroken run:
       a hole means a stuck bit. (A missing top bit can't be told apart
       from a narrower tag, so an unknown layout stays "unconfirmed".) */
    {
        short sh = 0;
        unsigned long addr, a, low;
        while (sh < 31 && (1L << sh) < t->dSpan) sh++;
        addr = 0xFFFFFFFFUL << sh;
        a = t->tMask & addr;
        low = a & (~a + 1);
        if (a == 0 || low != (1UL << sh) || ((a + low) & a) != 0) {
            t->result = kCardTagGap; return 0;
        }
    }

    LearnLayout(g, d, t->tMask, &t->tStride, &t->tSpan);
    if (t->tStride == 0) { t->result = kCardTagNone; return 0; }

    if (!ChipTests(g, t->tStride, t->tSpan, t->tMask, t)) {
        t->result = kCardTagFail; return 0;
    }
    /* Green only for Apple's whole 32K layout: a dead address line can make
       a bad card look like a smaller or wider-spaced one (a dead A2 turns
       8192 data entries into 4096 at stride 8, still spanning 32K). */
    t->result = (t->dStride == kApple32KDStride && t->dSpan == kApple32KSpan &&
                 t->tStride == kApple32KTStride && t->tSpan == kApple32KSpan &&
                 t->tMask == kApple32KTagMask)
                ? kCardPass : kCardPassTagUnknown;
    return 0;
}

/* Extended test (Option-click Run All Tests): repeat every chip test on the
   layout the first pass learned, like MacTest Pro's 128 passes. */
#define kExtPasses 128
/* One pass is the same tests in the same order, cut into steps so that interrupts
   come back on often: in one piece a pass held up the mouse for over a second
   (up to 1.2). Every step writes what it then reads, so nothing has to survive
   from one step to the next; the March test can't be cut. */
#define kExtSteps 16
static long CardRepeatFn(void *p)
{
    CardTest *t = (CardTest *)p;
    short s = t->step;
    Boolean ok;
    if (s < 13) {                                   /* data chips */
        volatile unsigned long *d = kCardData;
        ok = s < 6  ? PatternTest(d, t->dStride, t->dSpan, t->dMask, t, s, s + 1)
           : s < 9  ? Mod3Test(d, t->dStride, t->dSpan, t->dMask, t, false, s - 6, s - 5)
           : s < 12 ? Mod3Test(d, t->dStride, t->dSpan, t->dMask, t, true, s - 9, s - 8)
           :          MarchTest(d, t->dStride, t->dSpan, t->dMask, t);
        if (!ok) t->result = kCardDataFail;
    } else {                                        /* tag chips: a quarter of the cells */
        volatile unsigned long *g = kCardTag;
        ok = s == 13 ? PatternTest(g, t->tStride, t->tSpan, t->tMask, t, 0, 6)
           : s == 14 ? Mod3Test(g, t->tStride, t->tSpan, t->tMask, t, false, 0, 3) &&
                       Mod3Test(g, t->tStride, t->tSpan, t->tMask, t, true, 0, 3)
           :           MarchTest(g, t->tStride, t->tSpan, t->tMask, t);
        if (!ok) t->result = kCardTagFail;
    }
    return 0;
}

/* After DisableExtCache: does the hardware agree? Uses the RBV bit found
   by CheckRBV (or the documented bit 0 = disabled). With no RBV reading,
   only the call's own result can be used. */
static Boolean CacheReadsOff(CacheStateH h)
{
    unsigned char pb;
    short bit = (*h)->rbvBit;
    (*h)->offRBV = -1;
    /* Only a bit that was SEEN to follow enable/disable can confirm it. With
       none (rbvBit -1, or -2 = documented bit 0 assumed) the state is
       unconfirmed, so nothing is written. (MAME's RBV bit doesn't move.) */
#ifdef EMU_TRUST_CACHE_OFF              /* emulator test builds only */
    if (!(*h)->rbvRead || bit < 0) return true;
#endif
    if (!(*h)->rbvRead || bit < 0) return false;
    if (ReadRBV(&pb) < 0) return false;
    (*h)->offRBV = pb;
    return (pb & (1 << bit)) == ((*h)->rbvOff & (1 << bit));
}

/* Was the mouse clicked during the extended test? A quick click can be over before
   Button() sees it, but it still arrives in the event queue. (Up to 1.2 only Button()
   was asked: a quick click didn't stop the test, and afterwards the Finder handed it
   to the button under it, which started the test again.) The short wait lets the
   mouse report in. */
static Boolean ClickedToStop(void)
{
    EventRecord e;
    unsigned long ticks;
    Delay(2, (void *)&ticks);
    return Button() || OSEventAvail(mDownMask, &e);
}

static void RunCardTest(CacheStateH h, DialogPtr d, short numItems)
{
    CardTest t;
    long vm = 0;
    unsigned long cacr;
    CursHandle watch;

    (*h)->card = kCardNotRun;
    (*h)->passesDone = 0;
    (*h)->failPass = 0;
    (*h)->extStopped = 0;
    if ((*h)->machType != gestaltMacIIciType || !(*h)->is030 || (*h)->accel) return;

    (*h)->cacheLeftOff = 0;
    if (CacheLocked()) { (*h)->cacheLeftOff = 1; return; }

    /* Writes into the card are only safe with VM confirmed off. */
    if (Gestalt(gestaltVMAttr, &vm) != noErr) { (*h)->card = kCardNoVMInfo; return; }
    if (vm & 1) { (*h)->card = kCardSkippedVM; return; }

    /* Write only into Apple's test interface: like MacTest Pro, require both
       the data ($52000000) and tag ($52800000) windows to answer first. A card
       that decodes the slot broadly may have something other than RAM there. */
    if ((*h)->dataSlot != kSlotResponds || (*h)->tagSlot != kSlotResponds) {
        (*h)->card = kCardNoInterface; return;
    }

    /* The restart lock must exist before anything is written, so a failed
       flush afterwards can always keep the cache off. */
    if (!ArmLock()) { (*h)->card = kCardNoLock; return; }

    /* The external cache must confirm it is off - the call succeeds, and the
       RBV bit (when we found one) reads as "disabled" - or nothing is written.
       A cache that stayed fast when switched off is not off, whatever the bit
       says: writing to its chips could corrupt what it feeds the Mac. */
    (*h)->offResult = ExtCacheResult(kDisableExtCache);
    if ((*h)->offResult != 0 || !CacheReadsOff(h) || IgnoresSwitch(*h)) {
        if ((*h)->extWasOn != 0) { ExtCache(kFlushExtCache); ExtCache(kEnableExtCache); }
        (*h)->card = kCardNoCacheOff;
        return;
    }

    watch = GetCursor(watchCursor);
    if (watch) SetCursor(*watch);

    t.result = kCardNotRun;
    t.dMask = t.tMask = 0;
    t.dStride = t.dSpan = t.tStride = t.tSpan = 0;
    t.failOff = 0; t.failGot = t.failWant = 0; t.failTest = kTestPattern;

    /* External cache is off (checked above); 68030 data cache off too, so
       every access goes to the card's RAM itself. */
    {
        unsigned short sr = IntsOff();
        cacr = GetSetCACR(0);
        GetSetCACR((cacr & ~0x0100UL) | 0x0800UL);    /* DE off, clear D-cache */
        IntsRestore(sr);
    }

    if (Run52(CardTestFn, &t) < 0)
        t.result = kCardBusError;
    (*h)->passesDone = 1;

    /* Extended: more passes. Each step runs with interrupts off (a fraction of
       a second); between steps they come back on, so the clock and mouse keep
       going. The caches stay off throughout. A click stops it. */
    if ((*h)->extended && (t.result == kCardPass || t.result == kCardPassTagUnknown)) {
        short keep = t.result, pass;
        FlushEvents(mDownMask | mUpMask, 0);    /* the second half of a double-click */
        for (pass = 2; pass <= kExtPasses; pass++) {
            Str255 m;
            PSetC(m, "Extended test: pass ");
            PCatNum(m, pass);
            PCatC(m, " of 128 - click to stop");
            DrawVerdict(d, numItems, kItemStatus2, m);
            for (t.step = 0; t.step < kExtSteps; t.step++) {
                if (ClickedToStop()) { (*h)->extStopped = 1; break; }
                if (Run52(CardRepeatFn, &t) < 0) t.result = kCardBusError;
                if (t.result != keep) { (*h)->failPass = pass; break; }
            }
            if (t.step < kExtSteps) break;
            (*h)->passesDone = pass;
        }
        while (Button()) ;
        FlushEvents(mDownMask | mUpMask, 0);
        (*h)->extEnd = TickCount();             /* see kItemTest in hitDev */
    }

    {
        unsigned short sr = IntsOff();
        GetSetCACR(cacr | 0x0800UL);                    /* restore, clear D-cache */
        IntsRestore(sr);
    }

    /* We wrote over the tags and data: the cache may only come back on after
       a flush that succeeds. If it fails, leave the cache off. */
#ifdef FAKE_FLUSH_FAIL                  /* emulator test builds only */
    if (1) {
#else
    if (ExtCacheResult(kFlushExtCache) != 0) {
#endif
        (*h)->cacheLeftOff = 1;
        LockCacheOff();                 /* this panel won't re-enable it until restart */
    } else if ((*h)->extWasOn != 0) {
        ExtCache(kEnableExtCache);
    }

    (*h)->card    = t.result;
    (*h)->dMask   = t.dMask;   (*h)->tMask   = t.tMask;
    (*h)->dStride = t.dStride; (*h)->dSpan   = t.dSpan;
    (*h)->tStride = t.tStride; (*h)->tSpan   = t.tSpan;
    (*h)->failOff = t.failOff;
    (*h)->failGot = t.failGot; (*h)->failWant = t.failWant;
    (*h)->failTest = t.failTest;
    InitCursor();
}

/* ------------------------------------------------------------------ */
/* automatic test                                                       */

/* Is hardware in the slot? Any one of the three probes answering is enough:
   Apple's card answers $52000000 and $52800000 but never $520F0000, so that
   address alone must not decide (up to 1.1.3 it did, and a present Apple card
   that had stopped caching was called "no response" and not chip-tested). */
static Boolean AnyAnswer(CacheState *c)
{
    return c->slot == kSlotResponds || c->dataSlot == kSlotResponds ||
           c->tagSlot == kSlotResponds;
}

/* All three probes ran and none answered. (Not the opposite of AnyAnswer:
   with VM on, or before the test, the probes are unknown.) */
static Boolean AllSilent(CacheState *c)
{
    return c->slot == kSlotEmpty && c->dataSlot == kSlotEmpty &&
           c->tagSlot == kSlotEmpty;
}

/* Both of Apple's windows answer: MacTest Pro's rule for "a card is there". */
static Boolean AppleWindows(CacheState *c)
{
    return c->dataSlot == kSlotResponds && c->tagSlot == kSlotResponds;
}

/* The timing sweep found a cache, yet switching it off made no difference: it
   caches, but ignores the Mac's switch (or the System can't work it). */
static Boolean IgnoresSwitch(CacheState *c)
{
    return c->sizeKB > 0 && c->ratio100 < kAbsentRatio;
}

/* Try the chip test unless the slot is known to be empty. RunCardTest itself
   writes nothing unless both Apple windows answer, VM is off and the cache is
   confirmed off. */
static Boolean ChipTestWorthTrying(CacheState *c)
{
    return c->machType == gestaltMacIIciType && c->is030 && !c->accel &&
           (!AllSilent(c) || c->ratio100 >= kWorkingRatio);
}

/* May the Run button offer the chip test? Only where a click would really start it:
   not with Virtual Memory on, or with the cache left off after a failed flush. */
static Boolean ChipTestOffered(CacheState *c)
{
    return ChipTestWorthTrying(c) && !c->userMode &&
           !c->cacheLeftOff && c->state != kLockedOff;
}

/* A cache card is there but doesn't do its job: a fault, not just unclear.
   Not if a size was measured (then it does cache, and the switching is in
   doubt), nor without the System's cache calls (it can't be switched on). */
static Boolean CardFaulty(CacheState *c)
{
    return c->state == kCardNoSpeed && AppleWindows(c) && c->hwSupport && c->sizeKB <= 0;
}

/* Verdict of the Quick Check section (never uses the card RAM test). */
static void Verdict(CacheStateH h)
{
    CacheState *c = *h;
    if (c->machType != gestaltMacIIciType) {
        /* sweepN is only set there if the timing ran */
        if (c->sweepN)                  c->state = kTimingOnly;
        else if (c->state != kNoMemory) c->state = kNotIIci;
        return;
    }
    if (c->state == kNoMemory || c->state == kLockedOff) return;
    if (!c->is030) { c->state = kAccelerator; return; }
    if (!c->mainOK) { c->state = kDataError; return; }
    if (c->accel) { c->state = kAccelerator; return; }
    /* The speed-up is measured; a probe only says that something answered (a
       card need not decode any of them), so speed decides first. A measured
       size also proves a cache, even if switching it had no effect. */
    if (c->ratio100 >= kWorkingRatio)      c->state = kWorking;
    else if (c->ratio100 >= kAbsentRatio)  c->state = kInconclusive;
    else if (AnyAnswer(c) || c->sizeKB > 0) c->state = kCardNoSpeed;
    else if (AllSilent(c))                 c->state = kCardMissing;
    else                                   c->state = kNotDetected;
}

/* Verdict of the Full Test section. */
enum {
    kFullNotRun = 0, kFullRunning, kFullUnavailable, kFullEmptySlot, kFullVM,
    kFullNoCard, kFullNoRAM, kFullFailed, kFullPass, kFullNoAccess,
    kFullPassTagUnconfirmed,    /* data verified; tag width not yet known */
    kFullNotSafe,               /* VM or cache-off not confirmed: not run */
    kFullLeftOff                /* flush failed: cache left switched off */
};

static short FullVerdict(CacheState *c)
{
    if (c->cardPending) return kFullRunning;
    if (TimingOnly(c)) return kFullNotRun;      /* a IIsi's probes don't count here */
    if (c->cacheLeftOff) return kFullLeftOff;
    if (c->state != kNotTested && c->machType == gestaltMacIIciType &&
        (c->accel || !c->is030))       return kFullUnavailable;
    if (c->state != kNotTested && AllSilent(c) && c->card == kCardNotRun &&
        c->ratio100 < kWorkingRatio)
                                       return kFullEmptySlot;
    switch (c->card) {
        case kCardSkippedVM:  return kFullVM;
        case kCardBusError:
        case kCardFloat:
            /* Apple's test window is optional for card makers: if the cache
               clearly works, the card just doesn't offer chip-test access. */
            if (c->ratio100 >= kWorkingRatio) return kFullNoAccess;
            return (c->card == kCardFloat && AnyAnswer(c)) ? kFullNoRAM : kFullNoCard;
        case kCardDataFail:
        case kCardDataBits:
        case kCardTagFail:
        case kCardTagGap:
        case kCardTagNone:    return kFullFailed;
        case kCardNoVMInfo:
        case kCardNoLock:
        case kCardNoCacheOff: return kFullNotSafe;
        case kCardNoInterface:
            return c->ratio100 >= kWorkingRatio ? kFullNoAccess : kFullEmptySlot;
        /* All chips pass. Green only when the tag layout is the measured
           Apple 32K card's; any other card's layout stays unconfirmed. */
        case kCardPass:           return kFullPass;
        case kCardPassTagUnknown: return kFullPassTagUnconfirmed;
    }
    return kFullNotRun;
}

/* Model names by Gestalt machine ID (Apple's Gestalt.h). System 7.5's own
   list ('STR#' -16395) only holds family names such as "Macintosh", so
   that is used only for IDs missing here. The number is the CPU clock x10 the
   model was sold with, for 68020 and 68030 Macs; 0 = not needed. */
static const struct { unsigned char id; short mhz10; const char *name; } kModels[] = {
    {1, 0, "Macintosh 128K/512K"}, {2, 0, "Macintosh XL"}, {3, 0, "Macintosh 512Ke"},
    {4, 0, "Macintosh Plus"}, {5, 0, "Macintosh SE"}, {6, 157, "Macintosh II"},
    {7, 157, "Macintosh IIx"}, {8, 157, "Macintosh IIcx"}, {9, 157, "Macintosh SE/30"},
    {10, 0, "Macintosh Portable"}, {11, 250, "Macintosh IIci"}, {13, 400, "Macintosh IIfx"},
    {17, 0, "Macintosh Classic"}, {18, 200, "Macintosh IIsi"}, {19, 157, "Macintosh LC"},
    {20, 0, "Macintosh Quadra 900"}, {21, 250, "PowerBook 170"},
    {22, 0, "Macintosh Quadra 700"}, {23, 157, "Macintosh Classic II"},
    {24, 0, "PowerBook 100"}, {25, 157, "PowerBook 140"}, {26, 0, "Macintosh Quadra 950"},
    {27, 250, "Macintosh LC III"}, {29, 250, "PowerBook Duo 210"},
    {30, 0, "Macintosh Centris 650"}, {32, 330, "PowerBook Duo 230"},
    {33, 330, "PowerBook 180"}, {34, 250, "PowerBook 160"}, {35, 0, "Macintosh Quadra 800"},
    {36, 0, "Macintosh Quadra 650"}, {37, 157, "Macintosh LC II"},
    {38, 330, "PowerBook Duo 250"}, {44, 157, "Macintosh IIvi"}, {48, 313, "Macintosh IIvx"},
    {49, 157, "Macintosh Color Classic"}, {52, 0, "Macintosh Centris 610"},
    {53, 0, "Macintosh Quadra 610"}, {60, 0, "Macintosh Centris 660AV"},
    {0, 0, 0}
};

#define kMachineNameStrID (-16395)
static short StockMHz10(long id)
{
    short i;
    for (i = 0; kModels[i].id; i++)
        if (kModels[i].id == id) return kModels[i].mhz10;
    return 0;
}

/* 15% over what the model was sold with: an accelerator or a faster clock
   crystal. Timing can't say which. */
static Boolean AboveStock(CacheState *c)
{
    return c->stock10 && c->mhz10 * 100L > c->stock10 * 115L;
}

/* A stock IIfx has a 32 KB cache on its logic board. Timing can't tell it from a
   card, so only say so when the size matches and the CPU runs at its own speed. */
#define kMacIIfx 13                     /* Gestalt machine type, not in Retro68's headers */
static Boolean BuiltInCache(CacheState *c)
{
    return c->machType == kMacIIfx && c->sizeKB == 32 && !AboveStock(c);
}

static void MachineName(long id, unsigned char *out)
{
    short i;
    Handle sh;

    out[0] = 0;
    for (i = 0; kModels[i].id; i++)
        if (kModels[i].id == id) { PSetC(out, kModels[i].name); return; }

    /* not in the table: the System's family name, without its leading spaces */
    sh = GetResource('STR#', kMachineNameStrID);
    if (sh && *sh && id > 0) {
        unsigned char *p = (unsigned char *)*sh;
        short count = (short)((p[0] << 8) | p[1]);
        p += 2;
        if (id <= count) {
            unsigned char n, *q;
            for (i = 1; i < id; i++) p += p[0] + 1;
            n = p[0]; q = p + 1;
            while (n && *q == ' ') { q++; n--; }
            if (n > 63) n = 63;
            BlockMove(q, out + 1, n);
            out[0] = n;
        }
    }
}

/* IIsi: time the cache on and off, and look for the card (read only).
   Apple's technote HW 06 says the IIsi supports external cache cards through the
   same HWPriv calls as the IIci, and it has the same RBV at the same address
   (Linux, NetBSD). But RBV bits 0 and 3, which drive CENABLE and CFLUSH on the
   IIci, go nowhere on the IIsi's board (Macintosh Hardware Overview, Feb 1991,
   table 13.2). The adapter makes those signals by watching writes to the RBV, as
   Apple suggests (Bolle, 68kMLA, 2026-12-19). It drops CENABLE at reset, so the
   cache is off until something writes bit 0 low, whatever the RBV itself reads.
   So memory is timed before anything is switched: that shows whether the cache
   really was on, and it is put back that way (up to 1.2b5: the way bit 0 read,
   which could leave a cache on that had been off).
   From 1.2b6 none of this runs on opening the panel, only on Run Quick Test, and
   each step is named on screen first: if the Mac freezes, the step is still there.
   The card decodes $52xxxxxx itself, as in a IIci. Nothing is written to it. */

/* RBV port B. The emulator's bit 0 never moves: test builds can fake it. */
static Boolean SiRead(unsigned char *v, short fakeOff)
{
    if (ReadRBV(v) < 0) return false;
#ifdef FAKE_SI
    *v = (*v & 0xFE) | (fakeOff ? 1 : 0);
#else
    (void)fakeOff;
#endif
    return true;
}
#ifndef FAKE_SI_OFF
#define FAKE_SI_OFF 0                   /* 1 = the cache was off before the test */
#endif

/* "Step 6 of 9: reading $520F0000", on the line beside the big light. */
static void SiStep(DialogPtr d, short numItems, short n)
{
    static const char *const what[9] = {
        "timing memory", "turning the cache on", "finding its size", "checking data",
        "turning the cache off", "reading $520F0000", "reading $52000000",
        "reading $52800000", "putting the cache back" };
    Str255 s;
    PSetC(s, "Step ");
    PCatNum(s, n);
    PCatC(s, " of 9: ");
    PCatC(s, what[n - 1]);
    DrawVerdict(d, numItems, kItemStatus, s);
#ifdef FAKE_HANG                        /* emulator test builds: freeze at a step */
    if (n == FAKE_HANG) for (;;) ;
#endif
}

/* Nothing known yet about the IIsi's cache switch, and whether it may be tried. */
static void ClearIIsi(CacheStateH h)
{
    long vm = 0;

    (*h)->extWasOn = (*h)->rbvBit = (*h)->siFound = -1;
    (*h)->siFoundUs = 0;
    (*h)->siBack = 0;
    (*h)->hwSupport = 1;
    (*h)->rbvRead = 0;
    (*h)->slot = (*h)->dataSlot = (*h)->tagSlot = kSlotUnknown;
    (*h)->userMode = !(Gestalt(gestaltVMAttr, &vm) == noErr && !(vm & 1));
    (*h)->siTest = (*h)->userMode ? kSiVM : kSiNotAsked;    /* VM: can't read the RBV */
}

/* Before the timing: switch the cache on. siTest = kSiOn if bit 0 confirms it. */
static void StartIIsi(CacheStateH h, SweepBuf *b, DialogPtr d, short numItems)
{
    unsigned char v = 0;
    Boolean read;

    SiStep(d, numItems, 1);
    (*h)->siFoundUs = (long)BestOf((volatile long *)b->p);
    SiStep(d, numItems, 2);
    if (!SiRead(&v, FAKE_SI_OFF)) { (*h)->siTest = kSiNoReg; return; }
    (*h)->rbvRead = 1;
    (*h)->rbvBefore = (*h)->rbvAfter = (*h)->rbvOff = (*h)->rbvOn = v;

    (*h)->siTest = kSiNoCalls;
    if (GetOSTrapAddress(0xA198) == GetToolTrapAddress(0xA89F)) return;
    (*h)->siFlush = ExtCacheResult(kFlushExtCache);
    (*h)->siCalls = 1;
    if ((*h)->siFlush != 0) { (*h)->hwSupport = 0; return; }
    (*h)->extWasOn = (v & 1) ? 0 : 1;

    (*h)->siOn = ExtCacheResult(kEnableExtCache);
    (*h)->siCalls = 2;
    read = SiRead(&v, 0);
    (*h)->rbvOn = v;
    if ((*h)->siOn != 0 || !read || (v & 1)) {      /* not confirmed on */
        if (!(*h)->extWasOn) ExtCacheResult(kDisableExtCache);
        (*h)->siTest = kSiStaysOff;
        return;
    }
    (*h)->siTest = kSiOn;
}

/* After the timing with the cache on: off, time again, probe, put it back. */
static void FinishIIsi(CacheStateH h, SweepBuf *b, DialogPtr d, short numItems)
{
    unsigned char v = 0;
    unsigned long on, off = 0;
    Boolean moved, read;

    if ((*h)->siTest != kSiOn) return;
    on = BestOf((volatile long *)b->p);
    SiStep(d, numItems, 5);
    (*h)->siOff = ExtCacheResult(kDisableExtCache);
    (*h)->siCalls = 3;
    read = SiRead(&v, 1);
    (*h)->rbvOff = v;
    moved = (*h)->siOff == 0 && read && (v & 1);
    if (moved) {
        off = BestOf((volatile long *)b->p);
        (*h)->sweepOffUs = SweepTime(b->p, kSweepMinKB);    /* the graph's baseline */
#ifdef FAKE_FOUND                       /* emulator test builds: the three timings */
        on = 100000; off = FAKE_RATIO * 1000UL; (*h)->siFoundUs = FAKE_FOUND;
#endif
        /* A clear speed-up: which of the two was the first timing like? That beats
           the RBV, which an adapter's own reset doesn't change. */
        if (off * 100UL >= on * (unsigned long)kWorkingRatio)
            (*h)->siFound = (*h)->extWasOn = (unsigned long)(*h)->siFoundUs < (on + off) / 2;
        /* the same guarded reads as on the IIci, with the cache off */
        SiStep(d, numItems, 6);
        (*h)->slot     = Run52(SlotProbeFn, 0) < 0 ? kSlotEmpty : kSlotResponds;
        SiStep(d, numItems, 7);
        (*h)->dataSlot = Run52(DataProbeFn, 0) < 0 ? kSlotEmpty : kSlotResponds;
        SiStep(d, numItems, 8);
        (*h)->tagSlot  = Run52(TagProbeFn, 0)  < 0 ? kSlotEmpty : kSlotResponds;
#ifdef FAKE_SILENT                      /* emulator test builds: an empty adapter */
        (*h)->slot = (*h)->dataSlot = (*h)->tagSlot = kSlotEmpty;
#endif
    }
    SiStep(d, numItems, 9);
    if ((*h)->extWasOn || !moved) {
        /* never on again after a failed flush: it could hold old data */
        (*h)->siBackFlush = ExtCacheResult(kFlushExtCache);
#ifdef FAKE_BACK_FLUSH                  /* emulator test builds: that flush fails */
        (*h)->siBackFlush = FAKE_BACK_FLUSH;
#endif
        (*h)->siBack = 1;
        if ((*h)->siBackFlush == 0) {
            (*h)->siBackOn = ExtCacheResult(kEnableExtCache);
            (*h)->siBack = 2;
        } else {
            ExtCacheResult(kDisableExtCache);
        }
        read = SiRead(&v, (*h)->siBack == 1);
        if ((*h)->siBack != 2 || (*h)->siBackOn != 0 || !read || (v & 1)) {
            (*h)->rbvAfter = v;
            (*h)->siTest = kSiNotBack;
            (*h)->sweepOffUs = 0;
            return;
        }
    }
    (*h)->rbvAfter = v;
    if (!moved) { (*h)->siTest = kSiNoMove; return; }
    (*h)->rbvBit = 0;
    (*h)->onUs = (long)on;
    (*h)->offUs = (long)off;
    (*h)->ratio100 = on ? (long)((off * 100UL + on / 2) / on) : 0;
    (*h)->siTest = kSiDone;
}

/* Not a IIci: the CPU clock, the capacity sweep and the read-back test, all in
   our own memory. No privileged instruction, no hardware address and no cache
   switching (but for the IIsi: StartIIsi), so it is safe on any 68030 Mac,
   with Virtual Memory on or off.
   Not for the 68040: its own 4K data cache would look like the cache sought. */
static void TimeOtherMac(CacheStateH h, DialogPtr d, short numItems)
{
    Boolean si = IIsi(*h), sw;
    long proc = 0;
    CursHandle watch;
    SweepBuf sweep;

    (*h)->accel = 0;                /* that word is for the IIci's cache slot */
    (*h)->mhz10 = 0;
    (*h)->is030 = (Gestalt(gestaltProcessorType, &proc) == noErr && proc == 4);
    if (!(*h)->is030) return;
    SweepAlloc(&sweep);
    if (!sweep.p) { (*h)->state = kNoMemory; return; }
    watch = GetCursor(watchCursor);
    if (watch) SetCursor(*watch);
    (*h)->mhz10 = MeasureMHz10();
#ifdef FAKE_MHZ10                       /* emulator test builds */
    (*h)->mhz10 = FAKE_MHZ10;
#endif
    /* A IIsi's cache is switched only after a click on Run Quick Test. */
    if (si) ClearIIsi(h);
    sw = si && (*h)->siAsked && (*h)->siTest == kSiNotAsked;
    if (sw) { StartIIsi(h, &sweep, d, numItems); SiStep(d, numItems, 3); }
    SizeSweep(h, &sweep);
    if (sw) SiStep(d, numItems, 4);
    (*h)->mainOK = MainRAMTest((volatile long *)sweep.p, kSmallBytes);
    if (sw) FinishIIsi(h, &sweep, d, numItems);
    SweepFree(&sweep);
#ifdef FAKE_SWEEP                       /* emulator test builds: a cache's timings */
    {
        static const unsigned long us[9] = { FAKE_SWEEP };
        short i;
        for (i = 0; i < 9; i++) (*h)->sweepUs[i] = us[i];
        (*h)->sweepN = 9; (*h)->sweepMaxKB = 256; (*h)->sizeKB = FindSize(us, 9);
#ifdef FAKE_RATIO
        if ((*h)->siTest == kSiDone) { (*h)->ratio100 = FAKE_RATIO; (*h)->sweepOffUs = FAKE_OFF; }
#endif
    }
#endif
    InitCursor();
}

static void RunTest(CacheStateH h, DialogPtr d, short numItems)
{
    long mach = 0;
    Ptr buf;
    CursHandle watch;
    unsigned long on, off;
    SweepBuf sweep;

    if (Gestalt(gestaltMachineType, &mach) != noErr) mach = 0;
#ifdef kFakeMach                /* emulator test builds: pretend to be another Mac */
    mach = kFakeMach;
#endif
#ifdef kFakeMach                /* emulator test builds: pretend to be another Mac */
    mach = kFakeMach;
#endif
    (*h)->machType = mach;
    (*h)->stock10 = StockMHz10(mach);
    {
        unsigned char name[64];
        MachineName(mach, name);
        BlockMove(name, (*h)->machName, name[0] + 1);
    }
    (*h)->ratio100 = 0;
    (*h)->onUs = (*h)->offUs = 0;
    (*h)->mainOK = 1;
    (*h)->sizeKB = 0;
    (*h)->sweepMaxKB = 0;
    (*h)->sweepN = 0;
    (*h)->sweepOffUs = 0;
    (*h)->state = kNotTested;
    (*h)->siTest = kSiNotRun;
    (*h)->siFlush = (*h)->siOff = (*h)->siOn = (*h)->siCalls = 0;

    if (mach != gestaltMacIIciType) {
        TimeOtherMac(h, d, numItems);
        (*h)->siAsked = 0;              /* every run needs its own click */
        Verdict(h);
        return;
    }

    /* CPU: a 68040 can only be an accelerator, and must not run the
       68030-only code below (PMOVE, CACR bits). */
    {
        long proc = 0;
        if (Gestalt(gestaltProcessorType, &proc) != noErr) proc = 0;
        (*h)->is030 = (proc == 4);                  /* gestalt68030 */
    }
    (*h)->mhz10 = MeasureMHz10();
    (*h)->accel = !(*h)->is030 || (*h)->mhz10 >= kAccelMHz10;
    (*h)->slot = kSlotUnknown;
    (*h)->dataSlot = kSlotUnknown;
    (*h)->tagSlot = kSlotUnknown;
    if (!(*h)->is030) { Verdict(h); return; }

    /* With Virtual Memory on, System 7 runs programs in USER mode: moving to
       SR, MOVEC (VBR/CACR) and PMOVE (TT1) then crash with a privilege
       violation (error 7). Only Toolbox calls are safe there. An unknown VM
       state is treated the same way. */
    {
        long vm = 0;
        (*h)->userMode = !(Gestalt(gestaltVMAttr, &vm) == noErr && !(vm & 1));
#ifdef FAKE_VM                          /* emulator test builds: as if VM were on */
        (*h)->userMode = 1;
#endif
    }

    /* After a failed flush the cache stays off until restart: no switching,
       no timing, no chip test. */
    if (CacheLocked()) {
        (*h)->state = kLockedOff;
        (*h)->cacheLeftOff = 1;
        (*h)->extWasOn = 0;
        return;
    }

    /* Read-only slot probe, as DayStar's Power Central does on every IIci
       at startup: a guarded byte read at $520F0000 through TT1. A bus error
       means nothing in the cache slot answers. */
    if (!(*h)->userMode)
        (*h)->slot = Run52(SlotProbeFn, 0) < 0 ? kSlotEmpty : kSlotResponds;

    /* The on/off timing below also suits a 68030 DayStar PowerCache:
       Power Central itself switches that cache with HWPriv 4/5. */

    buf = NewPtr(kSmallBytes);
    if (!buf) { (*h)->state = kNoMemory; return; }

    watch = GetCursor(watchCursor);
    if (watch) SetCursor(*watch);

    CheckRBV(h);                     /* leaves the cache in its original state */

    /* time with the cache on, then off, then restore */
    if ((*h)->extWasOn != 1) { ExtCache(kFlushExtCache); ExtCache(kEnableExtCache); }   /* off or unknown */
    on = BestOf((volatile long *)buf);
    SweepAlloc(&sweep);
    SizeSweep(h, &sweep);            /* cache still on */
    (*h)->mainOK = MainRAMTest((volatile long *)buf, kSmallBytes);
    ExtCache(kDisableExtCache);
    off = BestOf((volatile long *)buf);
    if (sweep.p) (*h)->sweepOffUs = SweepTime(sweep.p, kSweepMinKB);    /* baseline */
    SweepFree(&sweep);
    /* Read-only probe of Apple's data window, with the external cache off
       as in the Full Test, whose first access is this same read. */
    if (!(*h)->userMode) {
        (*h)->dataSlot = Run52(DataProbeFn, 0) < 0 ? kSlotEmpty : kSlotResponds;
        (*h)->tagSlot  = Run52(TagProbeFn, 0)  < 0 ? kSlotEmpty : kSlotResponds;
#ifdef FAKE_EMPTY                       /* emulator test builds: an empty slot */
        (*h)->slot = (*h)->dataSlot = (*h)->tagSlot = kSlotEmpty;
#endif
    }
    if ((*h)->extWasOn != 0) { ExtCache(kFlushExtCache); ExtCache(kEnableExtCache); }

    (*h)->onUs = (long)on;
    (*h)->offUs = (long)off;
    (*h)->ratio100 = on ? (long)((off * 100UL + on / 2) / on) : 0;

    DisposePtr(buf);
    InitCursor();
#ifdef FAKE_SWEEP                       /* emulator test builds: a card's timings */
    {
        static const unsigned long us[9] = { FAKE_SWEEP };
        short i;
        for (i = 0; i < 9; i++) (*h)->sweepUs[i] = us[i];
        (*h)->sweepN = 9; (*h)->sweepMaxKB = 256;
        (*h)->sizeKB = FindSize(us, 9);
#ifdef FAKE_RATIO
        (*h)->sweepOffUs = FAKE_OFF; (*h)->ratio100 = FAKE_RATIO;
#endif
    }
#endif
    Verdict(h);
}

/* ------------------------------------------------------------------ */
/* which card is it?                                                    */

/* Card pictures by slomacuser. The IDs come from make_icon.py. */
enum {
    kIconPanel     = -4064,     /* the panel's own icon */
    kIconUnknown   = -4060,
    kIconNoCard    = -4059,
    kIconFastCache = -4058,
    kIconMicron    = -4057,
    kIconATTO      = -4056,
    kIconPowerCache= -4055,     /* dark board */
    kIconPowerGreen= -4054,     /* only when picked by hand */
    kIconTechWorks = -4053,     /* only when picked by hand */
    kIconApple     = -4052,
    kIconClone     = -4051,     /* only when picked by hand */
    kIconTechNew   = -4050,     /* only when picked by hand */
    kIconCrossed   = -4049      /* the panel's own icon, crossed out: not a IIci */
};

/* Pick the picture for the card in the slot. A card can't name itself, so
   this matches what was measured (which addresses answer, cache size, CPU
   speed) with the cards people have run the panel on:

                       $52000000  $520F0000  size
     Apple 32K         yes + tag  no          32K
     ATTO Cache C1     yes        yes         64K
     DayStar FastCache no         no          64K
     Micron Xceed      no         no         128K
     DayStar P31       yes        yes         32K   CPU 50 MHz

   Anything else gets the "?" picture. It only changes the picture and one
   line of the report: no test or verdict depends on it. */
static short CardIcon(CacheState *c)
{
    Boolean data = c->dataSlot == kSlotResponds, noData = c->dataSlot == kSlotEmpty;
    Boolean star = c->slot == kSlotResponds,     noStar = c->slot == kSlotEmpty;

    /* a IIsi's 20 MHz is often raised to 25, so only a IIci-style fast CPU counts */
    Boolean accel = c->accel || !c->is030 || (SiTimed(c) && c->mhz10 >= kAccelMHz10);

    /* No cache slot (not a IIci, nor a IIsi with an adapter): crossed out */
    if (c->state == kNotIIci || (TimingOnly(c) && !IIsi(c))) return kIconCrossed;
    if (TimingOnly(c) && !SiTimed(c)) return kIconPanel;   /* IIsi, cache not switched */

    if (accel) {
        /* With Power Central's cache off the P31 shows no size at all (-1). */
        if (c->is030 && data && star && (c->sizeKB == 32 || c->sizeKB == kNoStep))
            return kIconPowerCache;
        return kIconUnknown;
    }
    if (AllSilent(c) && c->ratio100 < kAbsentRatio && c->sizeKB <= 0) return kIconNoCard;
    if (c->ratio100 < kWorkingRatio) {
        /* Not caching, so no size to go by. Of the cards tested only Apple's
           answers both its windows but not $520F0000. */
        return (AppleWindows(c) && noStar && (c->sizeKB <= 0 || c->sizeKB == 32))
               ? kIconApple : kIconUnknown;
    }
    if (AppleWindows(c) && noStar && c->sizeKB == 32) return kIconApple;
    if (data && star && c->sizeKB == 64)       return kIconATTO;
    if (noData && noStar && c->sizeKB == 64)   return kIconFastCache;
    if (noData && noStar && c->sizeKB == 128)  return kIconMicron;
    return kIconUnknown;
}

static const char *CardIconName(short icon)
{
    switch (icon) {
        case kIconApple:      return "Apple IIci Cache Card";
        case kIconNoCard:     return "none detected";
        case kIconFastCache:  return "DayStar FastCache 64K";
        case kIconMicron:     return "Micron Xceed 128K";
        case kIconATTO:       return "ATTO Cache C1";
        case kIconPowerCache: return "DayStar PowerCache";
        case kIconPowerGreen: return "DayStar PowerCache (green)";
        case kIconTechWorks:  return "Technology Works 64K";
        case kIconTechNew:    return "Technology Works 64K (new)";
        case kIconClone:      return "Micron clone by Bolle";
        default:              return "unknown";
    }
}

/* The pop-up menu on the picture: the owner can name the card. That changes
   the picture and adds "User-selected card" to the report, nothing else. Menu items:
   1 = automatic, 2 = divider, 3... = kPicks[1]... */
#define kCardMenuID  20483
#define kPickCount   10
static const short kPicks[kPickCount + 1] = {
    0, kIconApple, kIconATTO, kIconFastCache, kIconPowerCache, kIconPowerGreen,
    kIconMicron, kIconClone, kIconTechWorks, kIconTechNew, kIconUnknown
};

static const char *PickName(short pick)
{
    if (kPicks[pick] == kIconUnknown)    return "Other";
    if (kPicks[pick] == kIconPowerCache) return "DayStar PowerCache (dark)";
    return CardIconName(kPicks[pick]);
}

/* The top of the panel: a small caption, worded as the match it is, over the
   card's name in bold. */
static void CardTitle(CacheState *c, Str255 cap, Str255 s)
{
    short icon = CardIcon(c);

    PSetC(cap, "Cache slot:");
    if (c->state == kNotTested || c->state == kNotIIci) {
        PSetC(cap, "Macintosh IIci");
        PSetC(s, "IIci Cache Check");
    } else if (c->pick) {               /* named by the owner, on any Mac tested */
        PSetC(cap, !TimingOnly(c) ? "Selected card:"
                   : IIsi(c)      ? "Selected card (experimental IIsi test):"
                                  : "Selected card (memory timing only):");
        PSetC(s, PickName(c->pick));
    } else if (SiTimed(c)) {
        PSetC(cap, icon == kIconUnknown || icon == kIconNoCard
                   ? "IIsi (experimental):" : "IIsi (experimental), likely card:");
        PSetC(s, icon == kIconNoCard ? "No card detected"
                 : icon == kIconUnknown ? "Card not identified" : CardIconName(icon));
    } else if (TimingOnly(c)) {
        PSetC(cap, IIsi(c) ? "Not a IIci: experimental IIsi test" : "Not a IIci: memory timing only");
        if (c->machName[0]) BlockMove(c->machName, s, c->machName[0] + 1);
        else PSetC(s, "Unknown model");
    } else if (icon == kIconNoCard) {
        PSetC(s, "No card detected");
    } else if (icon != kIconUnknown) {
        PSetC(cap, "Likely card:");
        PSetC(s, CardIconName(icon));
    } else {
        if (c->userMode) PSetC(cap, "Cache slot (Virtual Memory is on):");
        PSetC(s, c->accel || !c->is030 ? "Accelerator not identified" : "Card not identified");
    }
}

static void CardMenu(DialogPtr d, short numItems, CacheStateH h)
{
    short type, i; Handle ih; Rect r;
    GrafPtr savePort;
    Point pt;
    MenuHandle m;
    Str255 s;
    long choice;

    if ((*h)->state == kNotIIci) return;    /* nothing is tested on this Mac */
    m = NewMenu(kCardMenuID, (ConstStringPtr)"\p");
    if (!m) return;

    PSetC(s, "Automatic: ");
    i = CardIcon(*h);
    PCatC(s, i == kIconUnknown || i == kIconCrossed || i == kIconPanel
             ? "not identified" : CardIconName(i));
    /* AppendMenu reads "(" and "/" as commands; SetMenuItemText doesn't */
    AppendMenu(m, (ConstStringPtr)"\px");
    SetMenuItemText(m, 1, s);
    AppendMenu(m, (ConstStringPtr)"\p(-");
    for (i = 1; i <= kPickCount; i++) {
        AppendMenu(m, (ConstStringPtr)"\px");
        PSetC(s, PickName(i));
        SetMenuItemText(m, i + 2, s);
    }
    i = (*h)->pick ? (*h)->pick + 2 : 1;            /* the current choice */
    SetItemMark(m, i, checkMark);

    GetPort(&savePort);
    SetPort(d);
    GetDialogItem(d, numItems + kItemIcon, &type, &ih, &r);
    /* Always drop down from under the picture: the whole list stays on screen,
       and a quick click on the picture changes nothing. */
    pt.v = r.bottom + 2; pt.h = r.left;
    LocalToGlobal(&pt);
    InsertMenu(m, -1);
    choice = PopUpMenuSelect(m, pt.v, pt.h, 1);
    DeleteMenu(kCardMenuID);
    DisposeMenu(m);
    SetPort(savePort);

    if ((choice >> 16) != 0) {                      /* 0 = let go outside */
        i = (short)(choice & 0xFFFF);
        (*h)->pick = i >= 3 && i <= kPickCount + 2 ? i - 2 : 0;
    }
}

/* ------------------------------------------------------------------ */
/* display                                                              */

/* The line beside a big light: bold, or plain when bold wouldn't fit. */
static void DrawVerdict(DialogPtr d, short numItems, short item, Str255 s)
{
    short type; Handle ih; Rect r;
    GrafPtr savePort;
    Style st;

    GetPort(&savePort);
    SetPort(d);
    st = d->txFace;
    GetDialogItem(d, numItems + item, &type, &ih, &r);
    EraseRect(&r);
    TextFace(bold);
    if (StringWidth(s) > r.right - r.left) TextFace(normal);
    TruncString(r.right - r.left, s, 0 /* truncEnd */);
    MoveTo(r.left, r.top + 12);
    DrawString(s);
    TextFace(st);
    SetPort(savePort);
}

/* Screen devices and RGB colours need Color QuickDraw. A Plus or SE with a
   68030 accelerator passes the processor check but doesn't have it, and
   these calls would crash there (new in 1.2b11). */
static Boolean HasColorQD(void)
{
    long v;
#ifdef FAKE_NO_CQD              /* emulator test builds: as if there were none */
    return false;
#endif
    return Gestalt(gestaltQuickdrawVersion, &v) == noErr && v >= gestalt8BitQD;
}

/* The main screen, with or without Color QuickDraw. */
static void MainScreen(Rect *r)
{
    if (HasColorQD()) *r = (**GetMainDevice()).gdRect;
    else {
        GrafPtr wm;
        GetWMgrPort(&wm);
        *r = wm->portBits.bounds;
    }
}

/* Can this screen show the light colours? Not at 1 or 2 bits, nor in greys. */
static Boolean MonoScreen(void)
{
    GrafPtr p;
    Rect r;
    Point a, b;
    GDHandle gd;

    if (!HasColorQD()) return true;
    GetPort(&p);
    r = p->portRect;
    a.v = r.top; a.h = r.left; b.v = r.bottom; b.h = r.right;
    LocalToGlobal(&a);
    LocalToGlobal(&b);
    SetRect(&r, a.h, a.v, b.h, b.v);
    gd = GetMaxDevice(&r);
    if (!gd) gd = GetMainDevice();
    return (**(**gd).gdPMap).pixelSize <= 2 || !TestDeviceAttribute(gd, 0 /* gdDevType: colour */);
}

/* One indicator. In colour it is filled; on a black-and-white or grey
   screen the same five states are shapes: solid = green, X = red,
   half = yellow, striped = blue, empty = white. */
static void DrawLamp(Rect *r, long fill)
{
    if (!MonoScreen()) {
        ForeColor(fill);
        PaintOval(r);
        ForeColor(blackColor);
        FrameOval(r);
        return;
    }
    ForeColor(blackColor);
    EraseOval(r);
    FrameOval(r);
    if (fill == greenColor) {
        PaintOval(r);
    } else if (fill == redColor) {
        Boolean big = r->right - r->left > 12;
        short p = big ? 3 : 2, in = big ? 6 : 2;
        PenSize(p, p);
        MoveTo(r->left + in, r->top + in);
        LineTo(r->right - in - p, r->bottom - in - p);
        MoveTo(r->right - in - p, r->top + in);
        LineTo(r->left + in, r->bottom - in - p);
        PenNormal();
    } else if (fill == yellowColor) {
        PaintArc(r, 0, 180);
    } else if (fill == blueColor) {
        static const Pattern stripes = { { 0xFF, 0xFF, 0, 0, 0xFF, 0xFF, 0, 0 } };
        FillOval(r, &stripes);
        FrameOval(r);
    }
}

static void PaintLight(DialogPtr d, short numItems, short item, long fill)
{
    short type; Handle ih; Rect r;
    GetDialogItem(d, numItems + item, &type, &ih, &r);
    DrawLamp(&r, fill);
}

/* A result row is "Label\tValue"; a line with no tab is a message or an
   instruction: no light, and no explanation when clicked. */
static Boolean HasTab(Str255 s)
{
    short k;
    for (k = 1; k <= s[0]; k++) if (s[k] == '\t') return true;
    return false;
}

/* Each section has a big light plus one dot per row:
   green = good, red = a confirmed problem, yellow = unclear or partial,
   blue = accelerator, white = not tested, or for information only.
   An empty slot or a switched-off cache is a legitimate IIci, and can't be
   told from a dead card, so neither is red. */
typedef struct {
    long  qLight, fLight;
    long  qDot[kQRows], fDot[kFRows];
} Colors;

static Boolean SpeedMeasured(CacheState *c);
static long SpeedColor(CacheState *c);

/* "41,250 us", with the Mac's own micro sign */
static void PCatMicros(Str255 s, long us)
{
    if (us >= 1000) {
        PCatNum(s, us / 1000);
        PCatC(s, ",");
        us %= 1000;
        if (us < 100) PCatC(s, "0");
        if (us < 10)  PCatC(s, "0");
    }
    PCatNum(s, us);
    PCatC(s, " \xB5s");
}

/* How the IIsi's cache on/off test went, as a row value. */
static void SiText(CacheState *c, Str255 s)
{
    switch (c->siTest) {
        case kSiVM:       PCatC(s, "Skipped (VM on)"); break;
        case kSiNoCalls:  PCatC(s, "No System support"); break;
        case kSiNoReg:    PCatC(s, "Register not readable"); break;
        case kSiStaysOff: PCatC(s, "Won't switch on"); break;
        case kSiNoMove:   PCatC(s, "Bit 0 did not move"); break;
        case kSiNotBack:  PCatC(s, "Still off: restart"); break;
        case kSiDone:     PCatC(s, "RBV bit 0"); break;
        case kSiNotAsked: PCatC(s, "Click Run Quick Test"); break;
        default:          PCatC(s, "Not checked"); break;
    }
}

static long SiColor(CacheState *c)
{
    return c->siTest == kSiDone    ? greenColor
         : c->siTest == kSiNotBack ? redColor
         : c->siTest == kSiVM || c->siTest == kSiNotRun ||
           c->siTest == kSiNotAsked ? whiteColor : yellowColor;
}

/* Rows are "Label\tValue": the label is drawn at the left, the value
   right-aligned (DrawRow). A row with no tab is one plain line. */
static void QuickRows(CacheState *c, Str255 txt[kQRows], long dot[kQRows])
{
    Boolean tested = c->state != kNotTested;
    Boolean ci = c->machType == gestaltMacIIciType;
    Boolean helps = c->ratio100 >= kWorkingRatio;
    short i;

    for (i = 0; i < kQRows; i++) { txt[i][0] = 0; dot[i] = whiteColor; }
    if (!tested) { PSetC(txt[0], "Probes, switch, read times, capacity, data"); return; }
    if (!ci && !TimingOnly(c)) { MacLine(c, txt[0], 180); return; }

    if (c->state == kLockedOff) {
        PSetC(txt[0], "A chip test's flush failed: this panel");
        PSetC(txt[1], "keeps the cache OFF, but other software");
        PSetC(txt[2], "could turn it on. Restart now.");
        dot[1] = redColor;
        return;
    }

    /* 0: Apple's documented data and tag SRAM windows, read only */
    PSetC(txt[0], "Apple test window\t");
    if (c->dataSlot == kSlotResponds && c->tagSlot == kSlotResponds) {
        PCatC(txt[0], "Data + tag");      /* MacTest Pro's "card is there" */
        dot[0] = greenColor;
    } else if (c->dataSlot == kSlotResponds || c->tagSlot == kSlotResponds) {
        /* one window only: not an Apple-style card */
        PCatC(txt[0], c->dataSlot == kSlotResponds ? "Data only" : "Tag only");
        dot[0] = helps ? whiteColor : yellowColor;
    } else if (c->dataSlot == kSlotEmpty) {
        /* normal for an empty slot, and for cards that don't decode it */
        PCatC(txt[0], "No response");
        dot[0] = whiteColor;
    } else {
        PCatC(txt[0], c->userMode ? "Skipped (VM on)" : "Not checked");
    }

    /* 1: DayStar's address; the Apple card doesn't answer it */
    PSetC(txt[1], "DayStar probe\t");
    if (c->slot == kSlotResponds) {
        PCatC(txt[1], "Responding");
        dot[1] = greenColor;
    } else if (c->slot == kSlotEmpty) {
        PCatC(txt[1], "No response");
        dot[1] = whiteColor;
    } else {
        PCatC(txt[1], c->userMode ? "Skipped (VM on)" : "Not checked");
    }

    /* 2: which register bit controls the cache (on or off is in the rows above) */
    PSetC(txt[2], "Cache control\t");
    if (!c->is030) {
        PCatC(txt[2], "Not checked");
    } else if (!c->hwSupport) {
        PCatC(txt[2], "No System support");
        dot[2] = yellowColor;
    } else if (c->rbvBit >= 0 || c->rbvBit == -2) {
        PCatC(txt[2], "RBV bit ");
        PCatNum(txt[2], c->rbvBit >= 0 ? c->rbvBit : 0);
        if (!c->extWasOn)        PCatC(txt[2], " (switched off)");
        else if (c->rbvBit == -2) PCatC(txt[2], " (did not move)");
        dot[2] = (c->extWasOn && c->rbvBit >= 0) ? greenColor : yellowColor;
    } else {
        PCatC(txt[2], c->userMode ? "Not read (VM on)" : "Can't tell");
        dot[2] = yellowColor;
    }

    /* 3, 4: the raw times behind the speed-up row above. Green with a real
       speed-up; otherwise just numbers, never a fault (white). */
    PSetC(txt[3], "Read time, cache on\t");
    PSetC(txt[4], "Read time, cache off\t");
    if (TimingOnly(c)) {
        static const char *const lab[5] = { "Apple test window", "DayStar probe",
            "Cache control", "Read time, cache on", "Read time, cache off" };
        for (i = SiTimed(c) ? 2 : 0; i < 5; i++) {      /* IIsi: 0 and 1 were probed */
            PSetC(txt[i], lab[i]);
            PCatC(txt[i], "\t");
            if (i == 2 && IIsi(c)) {
                SiText(c, txt[i]);
                dot[i] = SiColor(c);
            } else if (i > 2 && SiTimed(c)) {
                PCatMicros(txt[i], i == 3 ? c->onUs : c->offUs);
                dot[i] = helps ? greenColor : whiteColor;
            } else {
                PCatC(txt[i], !IIsi(c) ? "Not run (IIci only)" : i > 2 ? "Not measured" : "Not checked");
                dot[i] = whiteColor;
            }
        }
    } else if (SpeedMeasured(c)) {
        PCatMicros(txt[3], c->onUs);
        PCatMicros(txt[4], c->offUs);
        dot[3] = dot[4] = helps ? greenColor : whiteColor;
    } else {
        PCatC(txt[3], "Not measured");
        PCatC(txt[4], "Not measured");
    }

    /* 5: cache size, from where the read time steps up */
    PSetC(txt[5], "Measured capacity\t");
    if (c->sizeKB > 0) {
        PCatNum(txt[5], c->sizeKB);
        PCatC(txt[5], " KB");
        dot[5] = greenColor;
    } else if (c->sizeKB == kStepUnclear) {
        PCatC(txt[5], "Unclear: run again");
        dot[5] = yellowColor;
    } else if (c->sizeKB < 0 && helps) {
        PCatC(txt[5], "Over ");
        PCatNum(txt[5], c->sweepMaxKB);
        PCatC(txt[5], " KB?");
        dot[5] = yellowColor;
    } else if (c->sizeKB < 0) {
        PCatC(txt[5], "No cache seen");
    } else {
        PCatC(txt[5], "Not measured");
    }

    /* 6: does data come back correctly through the cache? */
    PSetC(txt[6], "Data verification\t");
    if (!c->is030 || c->state == kNoMemory) {
        PCatC(txt[6], "Not checked");
    } else if (c->mainOK && (helps || IgnoresSwitch(c))) {
        PCatC(txt[6], "Passed");
        dot[6] = greenColor;
    } else if (c->mainOK) {
        /* no working cache: the reads came straight from RAM, so this
           checked nothing about a cache */
        PCatC(txt[6], "Passed (no cache in use)");
    } else {
        PCatC(txt[6], "Data error");
        dot[6] = redColor;
    }
}

/* "FAILED March +01230 = $FFFF0F00" */
static void FailText(Str255 s, CacheState *c)
{
    static const char *names[4] = { "", "Mod-3 up ", "Mod-3 down ", "March " };
    PCatC(s, "FAILED ");
    if (c->failTest > 0 && c->failTest < 4) PCatC(s, names[c->failTest]);
    PCatC(s, "+");
    PCatHex(s, c->failOff, 5);
    PCatC(s, " = ");
    PCatHex(s, c->failGot, 8);
}

/* "8192 x 32" (entries x bits) */
static void DescribeRAM(Str255 s, long stride, long span, unsigned long mask)
{
    long entries = stride ? span / stride : 0;
    if (span >= kMaxSpan) PCatC(s, "\xB3");             /* >= */
    PCatNum(s, entries);
    PCatC(s, " x ");
    PCatNum(s, BitCount(mask));
}

static void FullRows(CacheState *c, Str255 txt[kFRows], long dot[kFRows])
{
    short i;
    for (i = 0; i < kFRows; i++) { txt[i][0] = 0; dot[i] = whiteColor; }

    if (FullVerdict(c) == kFullNoAccess) {
        PSetC(txt[0], "Data SRAM\tNo test access");
        PSetC(txt[1], "Tag SRAM\tNo test access");
        return;
    }
    switch (c->card) {
        case kCardSkippedVM:
            PSetC(txt[0], "Open the Memory control panel, turn off Virtual Memory");
            PSetC(txt[1], "and restart your Macintosh.");
            dot[0] = yellowColor;
            break;
        case kCardNoVMInfo:
            PSetC(txt[0], "System didn't say whether VM is on,");
            PSetC(txt[1], "so nothing was written to the card");
            dot[0] = yellowColor;
            break;
        case kCardNoLock:
            PSetC(txt[0], "No system memory for the restart lock,");
            PSetC(txt[1], "so nothing was written to the card");
            dot[0] = yellowColor;
            break;
        case kCardNoCacheOff:
            PSetC(txt[0], "Cache off not confirmed: call ");
            PCatNum(txt[0], c->offResult);
            if (IgnoresSwitch(c)) {
                PSetC(txt[0], "The cache stays on when switched off,");
            } else if (c->offRBV >= 0) {
                PCatC(txt[0], ", RBV ");
                PCatHex(txt[0], (unsigned long)c->offRBV, 2);
                PCatC(txt[0], " (off ");
                PCatHex(txt[0], (unsigned long)c->rbvOff, 2);
                PCatC(txt[0], ")");
            }
            PSetC(txt[1], "so nothing was written to the card");
            dot[0] = yellowColor;
            break;
        case kCardDataBits:
            PSetC(txt[0], "Data SRAM\tFAILED: bits ");
            PCatHex(txt[0], c->dMask, 8);
            dot[0] = redColor;
            PSetC(txt[1], "Tag SRAM\tNot tested");
            break;
        case kCardBusError:
            PSetC(txt[0], "Data SRAM\tNo response");
            dot[0] = redColor;
            PSetC(txt[1], "Tag SRAM\tNot tested");
            break;
        case kCardFloat:
            PSetC(txt[0], "Data SRAM\tStores nothing");
            dot[0] = redColor;
            PSetC(txt[1], "Tag SRAM\tNot tested");
            break;
        case kCardDataFail:
            PSetC(txt[0], "Data SRAM\t");
            FailText(txt[0], c);
            dot[0] = redColor;
            PSetC(txt[1], "Tag SRAM\tNot tested");
            break;
        case kCardPass:
        case kCardPassTagUnknown:
        case kCardTagFail:
        case kCardTagNone:
        case kCardTagGap:
            if (c->card == kCardPassTagUnknown &&
                (c->dStride != kApple32KDStride || c->dSpan != kApple32KSpan)) {
                PSetC(txt[0], "Data SRAM\tPassed (unknown layout), ");     /* not Apple's layout */
                dot[0] = yellowColor;
            } else {
                PSetC(txt[0], "Data SRAM\tPassed, ");
                dot[0] = greenColor;
            }
            DescribeRAM(txt[0], c->dStride, c->dSpan, c->dMask);
            if (c->card == kCardTagNone) {
                PSetC(txt[1], "Tag SRAM\tFAILED: no bits");
                dot[1] = redColor;
            } else if (c->card == kCardTagGap) {
                PSetC(txt[1], "Tag SRAM\tFAILED: bits ");
                PCatHex(txt[1], c->tMask, 8);
                dot[1] = redColor;
            } else if (c->card == kCardTagFail) {
                PSetC(txt[1], "Tag SRAM\t");
                FailText(txt[1], c);
                dot[1] = redColor;
            } else if (c->card == kCardPass) {
                PSetC(txt[1], "Tag SRAM\tPassed, ");
                DescribeRAM(txt[1], c->tStride, c->tSpan, c->tMask);
                dot[1] = greenColor;
            } else {
                /* layout not a known card's: show what was found, yellow */
                PSetC(txt[1], "Tag SRAM\tPassed (unknown layout), ");
                DescribeRAM(txt[1], c->tStride, c->tSpan, c->tMask);
                dot[1] = yellowColor;
            }
            break;
        default:
            if (c->state == kNotIIci || TimingOnly(c)) {
                PSetC(txt[0], "Data SRAM (cached data)\tNot run (IIci only)");
                PSetC(txt[1], "Tag SRAM (cache addresses)\tNot run (IIci only)");
                break;
            }
            if (c->userMode && FullVerdict(c) == kFullNotRun) {     /* as kCardSkippedVM */
                PSetC(txt[0], "Open the Memory control panel, turn off Virtual Memory");
                PSetC(txt[1], "and restart your Macintosh.");
                break;
            }
            PSetC(txt[0], "Data SRAM (cached data)\tNot tested");
            PSetC(txt[1], "Tag SRAM (cache addresses)\tNot tested");
            break;
    }
}

static long QuickColor(CacheState *c)
{
    switch (c->state) {
        case kWorking:      return greenColor;
        case kTimingOnly:
            if (!c->mainOK || c->siTest == kSiNotBack) return redColor;
            if (SiTimed(c) && c->ratio100 >= kWorkingRatio) return greenColor;
            return c->sizeKB > 0 ? greenColor
                 : c->sizeKB == kStepUnclear ? yellowColor : whiteColor;
        case kDataError:
        case kLockedOff:    return redColor;
        case kNotDetected:
        case kCardMissing:
        case kInconclusive: return yellowColor;
        case kCardNoSpeed:  return CardFaulty(c) ? redColor : yellowColor;
        case kAccelerator:
            return (c->is030 && c->ratio100 >= kWorkingRatio) ? greenColor : blueColor;
    }
    return whiteColor;
}

static long FullColor(short f)
{
    switch (f) {
        case kFullPass:    return greenColor;
        case kFullVM:
        case kFullNotSafe:
        case kFullPassTagUnconfirmed: return yellowColor;
        case kFullLeftOff: return redColor;
        case kFullNoCard:
        case kFullNoRAM:
        case kFullFailed:  return redColor;
    }
    return whiteColor;
}

/* One result row: "Label\tValue" draws the label at the left and the value
   right-aligned; text with no tab is one plain line. Long text is cut
   with an ellipsis rather than run past the panel's edge. */
static void DrawRow(DialogPtr d, short numItems, short item, Str255 s)
{
    short type, k, w, y;
    Handle ih;
    Rect r;
    Str255 lab, val;

    GetDialogItem(d, numItems + item, &type, &ih, &r);
    EraseRect(&r);
    if (!s[0]) return;
    y = r.top + 11;
    for (k = 1; k <= s[0] && s[k] != '\t'; k++) ;
    if (k > s[0]) {
        BlockMove(s, lab, s[0] + 1);
        TruncString(r.right - r.left - 12, lab, 0 /* truncEnd */);
        MoveTo(r.left + 12, y);      /* in line with the text beside the big light */
        DrawString(lab);
        return;
    }
    lab[0] = k - 1;
    BlockMove(s + 1, lab + 1, lab[0]);
    val[0] = s[0] - k;
    BlockMove(s + k + 1, val + 1, val[0]);
    TruncString(203, val, 0 /* truncEnd */);
    w = StringWidth(val);
    MoveTo(r.right - w, y);
    DrawString(val);
    TruncString(r.right - w - 10 - r.left, lab, 0 /* truncEnd */);
    MoveTo(r.left, y);
    DrawString(lab);
}

static short QRowItem(short i) { return i < 5 ? kItemQRow + i : i == 5 ? kItemQRow6 : kItemQRow7; }
static short QDotItem(short i) { return i < 5 ? kItemQDot + i : i == 5 ? kItemQDot6 : kItemQDot7; }

/* Only result rows get a dot: no text or an instruction, no dot. */
static void DotOrBlank(DialogPtr d, short numItems, short item, long fill, Str255 s)
{
    if (HasTab(s)) {
        PaintLight(d, numItems, item, fill);
    } else {
        short type; Handle ih; Rect r;
        GetDialogItem(d, numItems + item, &type, &ih, &r);
        EraseRect(&r);
    }
}

/* Quick Check verdict, shared by both views. */
static void QuickVerdictText(CacheState *c, Str255 s)
{
    switch (c->state) {
        case kNotTested:    PSetC(s, "Checking\xC9"); break;
        case kWorking:      PSetC(s, "Cache card is working"); break;
        case kNotDetected:  PSetC(s, "No speed-up detected"); break;
        case kInconclusive: PSetC(s, "Small speed-up: run the test again"); break;
        case kDataError:
            /* with no cache in the slot the Mac's own RAM gave the bad data */
            PSetC(s, AllSilent(c) && c->ratio100 < kWorkingRatio && c->sizeKB <= 0
                     ? "Memory data error, no cache in use" : "Cache data error");
            break;
        case kNotIIci:      PSetC(s, "This Mac is not a IIci"); break;
        case kTimingOnly:
            if (!c->mainOK)         PSetC(s, "Memory data error");
            else if (c->siTest == kSiNotBack) PSetC(s, "Cache didn't switch back on: restart");
            else if (SiTimed(c) && c->ratio100 >= kWorkingRatio) PSetC(s, "Cache is working");
            else if (c->sizeKB > 0) { PSetC(s, "Cache seen by timing: "); PCatNum(s, c->sizeKB); PCatC(s, " KB"); }
            else if (c->sizeKB == kStepUnclear) PSetC(s, "Timing unclear: run the test again");
            else if (c->siTest == kSiNotAsked) PSetC(s, "No cache seen yet: Run Quick Test");
            else                    PSetC(s, "No cache seen");
            break;
        case kNoMemory:     PSetC(s, "Not enough memory to test"); break;
        case kLockedOff:    PSetC(s, "Flush failed - restart now"); break;
        case kCardMissing:  PSetC(s, "No working cache: no response, no speed-up"); break;
        case kCardNoSpeed:
            PSetC(s, c->sizeKB > 0     ? "Cache found, but switching it has no effect"
                     : CardFaulty(c)   ? "Card present but NOT caching"
                                       : "Something answers, but no speed-up");
            break;
        case kAccelerator:
            PSetC(s, (c->is030 && c->ratio100 >= kWorkingRatio)
                     ? "Accelerator: its cache is working"
                     : "Accelerator in the cache slot");
            break;
        default:            PSetC(s, ""); break;
    }
}

/* ---- simple view ---- */

/* "This Mac\tMacintosh SE/30 (ID 9)", the value shortened to fit width
   (needs the panel's port set, for StringWidth). */
static void MacLine(CacheState *c, Str255 s, short width)
{
    Str255 v;
    short form;
    for (form = 0; form < 2; form++) {
        v[0] = 0;
        if (c->machName[0]) {
            BlockMove(c->machName + 1, v + 1, c->machName[0]);
            v[0] = c->machName[0];
        } else {
            PCatC(v, "Unknown model");
        }
        PCatC(v, form == 0 ? " (ID " : "");
        if (form == 0) { PCatNum(v, c->machType); PCatC(v, ")"); }
        if (!width || StringWidth(v) <= width) break;
    }
    PSetC(s, "This Mac\t");
    BlockMove(v + 1, s + s[0] + 1, v[0]);
    s[0] += v[0];
}

static Boolean SpeedMeasured(CacheState *c)
{
    return c->state != kNotTested && c->machType == gestaltMacIIciType &&
           c->is030 && c->state != kNoMemory && c->ratio100 > 0;
}

static long SpeedColor(CacheState *c)
{
    if (c->ratio100 >= kWorkingRatio) return greenColor;
    return CardFaulty(c) ? redColor : yellowColor;
}

/* "Cache speed-up\t1.45x" */
static void SpeedText(CacheState *c, Str255 s)
{
    s[0] = 0;
    if (c->machType != gestaltMacIIciType) return;
    PSetC(s, "Cache speed-up\t");
    if (!SpeedMeasured(c)) { PCatC(s, "Not measured"); return; }
    PCatFixed2(s, c->ratio100);
    PCatC(s, "x");
    if (c->ratio100 < kWorkingRatio && c->ratio100 >= kAbsentRatio) PCatC(s, " (small)");
    else if (c->ratio100 < kAbsentRatio) PCatC(s, " (none)");
}

/* How much faster the last block that fits reads than the biggest one, x100.
   From the sweep alone: the cache itself is never switched. */
static long FitGain(CacheState *c)
{
    short i = 0;
    while ((1 << i) < c->sizeKB) i++;
    if (c->sizeKB <= 0 || c->sweepN < 2 || i >= c->sweepN || !c->sweepUs[i]) return 0;
    return (long)((c->sweepUs[c->sweepN - 1] * 100UL + c->sweepUs[i] / 2) / c->sweepUs[i]);
}

static void SimpleRows(CacheState *c, Str255 txt[kSRows], long dot[kSRows])
{
    Boolean ci = c->machType == gestaltMacIIciType;
    Boolean accel = c->accel || !c->is030;
    short i;

    for (i = 0; i < kSRows; i++) { txt[i][0] = 0; dot[i] = whiteColor; }
    if (c->state == kNotTested) {
        PSetC(txt[0], "Checking this Mac, CPU, cache card and speed");
        return;
    }
    MacLine(c, txt[0], 170);
    dot[0] = ci ? greenColor : whiteColor;
    if (TimingOnly(c)) {
        PSetC(txt[1], "Processor\t68030 @ ");
        PCatNum(txt[1], (c->mhz10 + 5) / 10);
        PCatC(txt[1], " MHz");
        if (AboveStock(c)) {
            PCatC(txt[1], " (stock ");
            PCatNum(txt[1], (c->stock10 + 5) / 10);
            PCatC(txt[1], ")");
        }
        PSetC(txt[2], BuiltInCache(c) ? "Cache\t" : "External cache\t");
        PSetC(txt[3], "Cache enabled\t");
        PSetC(txt[4], "Reads that fit the cache\t");
        if (c->sizeKB > 0) {
            PCatNum(txt[2], c->sizeKB);
            PCatC(txt[2], BuiltInCache(c) ? " KB, built in" : " KB, by timing");
            PCatC(txt[3], "Yes, by timing");
            PCatFixed2(txt[4], FitGain(c));
            PCatC(txt[4], "x faster");
            dot[2] = dot[3] = dot[4] = greenColor;
        } else {
            if (c->sizeKB == kStepUnclear) {
                PCatC(txt[2], "Unclear: run again");
                dot[2] = yellowColor;
            } else PCatC(txt[2], "Not detected");
            PCatC(txt[3], "Can't tell");
            PCatC(txt[4], "Not measured");
        }
        if (c->siTest == kSiNotBack) {
            PSetC(txt[3], "Cache enabled\tStill off: restart");
            dot[3] = redColor;
        } else if (SiTimed(c)) {            /* IIsi: really switched on and off */
            Boolean on = c->ratio100 >= kWorkingRatio;
            PSetC(txt[3], "Cache enabled\t");
            PCatC(txt[3], !c->extWasOn ? "No (on for this test)"
                          : on || c->sizeKB > 0 ? "Yes" : "Switch is on");
            if (!c->extWasOn) dot[3] = yellowColor;
            PSetC(txt[4], "Cache speed-up\t");
            PCatFixed2(txt[4], c->ratio100);
            PCatC(txt[4], on ? "x" : c->ratio100 >= kAbsentRatio ? "x (small)"
                               : c->sizeKB > 0 ? "x (ignores the switch)" : "x (none)");
            dot[4] = on ? greenColor
                   : c->sizeKB > 0 || c->ratio100 >= kAbsentRatio ? yellowColor : whiteColor;
        }
        return;
    }
    if (!ci) return;

    /* 1: CPU */
    if (!c->is030) {
        PSetC(txt[1], "Processor\tAccelerator (not 68030)");
        dot[1] = blueColor;
    } else {
        PSetC(txt[1], "Processor\t68030 @ ");
        PCatNum(txt[1], (c->mhz10 + 5) / 10);
        PCatC(txt[1], c->accel ? " MHz (accelerator)" : " MHz");
        dot[1] = c->accel ? blueColor : greenColor;
    }

    if (c->state == kLockedOff) {
        PSetC(txt[2], "External cache\tNot checked");
        PSetC(txt[3], "Cache enabled\tOFF until restart");
        dot[3] = redColor;
        PSetC(txt[4], "Cache speed-up\tNot measured");
        return;
    }

    /* 2: is a cache card there? */
    PSetC(txt[2], "External cache\t");
    if (accel) {
        PCatC(txt[2], "Accelerator");
        dot[2] = blueColor;
    } else if (c->state == kNoMemory) {
        PCatC(txt[2], "Not checked");
    } else if (c->ratio100 >= kWorkingRatio) {
        PCatC(txt[2], "Detected");
        if (c->sizeKB > 0) {
            PCatC(txt[2], ", ");
            PCatNum(txt[2], c->sizeKB);
            PCatC(txt[2], " KB");
        }
        dot[2] = greenColor;
    } else if (AnyAnswer(c) || c->sizeKB > 0) {
        if (c->sizeKB > 0) {                /* sized, so it does cache */
            PCatC(txt[2], "Detected, ");
            PCatNum(txt[2], c->sizeKB);
            PCatC(txt[2], " KB");
        } else {
            PCatC(txt[2], c->ratio100 >= kAbsentRatio ? "Present, small speed-up"
                                                      : "Present, no speed-up");
        }
        dot[2] = CardFaulty(c) ? redColor : yellowColor;
    } else if (c->ratio100 >= kAbsentRatio) {
        PCatC(txt[2], "Inconclusive \xD1 run test");
        dot[2] = yellowColor;
    } else {
        PCatC(txt[2], "Not detected");
        dot[2] = yellowColor;
    }

    /* 3: is the cache switched on? */
    PSetC(txt[3], "Cache enabled\t");
    if (!c->is030) {
        PCatC(txt[3], "Not checked");
    } else if (!c->hwSupport) {
        PCatC(txt[3], "No System support");
        dot[3] = yellowColor;
    } else if (c->rbvBit == -1) {
        PCatC(txt[3], c->userMode ? "Not read (VM on)" : "Can't tell");
        dot[3] = yellowColor;
    } else if (c->extWasOn) {
        PCatC(txt[3], "Yes");
        dot[3] = greenColor;
    } else {
        PCatC(txt[3], "NO");
        dot[3] = yellowColor;
    }

    /* 4: speed */
    SpeedText(c, txt[4]);
    if (SpeedMeasured(c)) {
        dot[4] = SpeedColor(c);
        /* An accelerator's own cache needn't follow the Mac's cache switch
           (the P31 didn't, with Power Central off): no speed-up is no fault. */
        if (accel && c->ratio100 < kAbsentRatio) {
            PSetC(txt[4], "Cache speed-up\t");
            PCatFixed2(txt[4], c->ratio100);
            PCatC(txt[4], "x (accelerator cache off?)");
            dot[4] = whiteColor;
        }
    }
}

/* How far up a window this high, now at 'top', has to go to fit its screen
   (0 if it fits). It never goes up under the menu bar. 'fits' gets the greatest
   height that screen has room for. */
static short MoveUpBy(DialogPtr d, short top, short height, short *fits)
{
    Rect g = d->portRect;
    short room, least, bar = GetMBarHeight();

    if (HasColorQD()) {
        GDHandle gd;
        LocalToGlobal((Point *)&g.top);
        LocalToGlobal((Point *)&g.bottom);
        *fits = height;
        gd = GetMaxDevice(&g);
        if (!gd) return 0;
        g = (**gd).gdRect;
        if (gd != GetMainDevice()) bar = 0;     /* no menu bar on that screen */
    } else
        MainScreen(&g);
#ifdef FAKE_SCREEN_H            /* emulator test builds: a shorter screen */
    g.bottom = g.top + FAKE_SCREEN_H;
#endif
    least = g.top + 20 + bar;                           /* 20: title bar */
    *fits = g.bottom - 3 - least;
    room = g.bottom - 3 - height;                       /* 3: frame and shadow */
    if (room < least) room = least;
    return top > room ? top - room : 0;
}

/* Simple view = the window down to kSimpleBottom; Advanced grows it
   downward to show the Quick Check rows and, on a IIci, the Full Test (no
   other Mac can run it, and without it the view fits an SE/30's screen).
   If the window is too low for that it moves up, and back again for Simple. */
/* The scroll bar (new in 1.2.1). The Advanced view is 395 high, too tall for an
   SE/30 or a 512x384 screen. There the window stops at the bottom of the screen, and the part
   below the buttons scrolls by whole rows: first the heading goes, then a row at a
   time. Only the items' rectangles move, and everything draws and finds clicks by
   those. */
static short PaneShift(short row)       /* pixels up, with this many steps scrolled */
{
    return row ? 22 + 14 * (row - 1) : 0;       /* 22: heading, 175 to 194 */
}

/* Put the items below the buttons where they belong with the view scrolled to 'row'.
   One scrolled off the top goes far to the right, as HideDialogItem does, so that it
   can't take a click meant for the buttons. */
static void PlacePane(DialogPtr d, short numItems, CacheStateH h, short row)
{
    short type, i, by = PaneShift((*h)->scrolled) - PaneShift(row);
    Handle ih; Rect r;

    for (i = kItemQHead; i <= kItemQDot7; i++) {
        if (i == kItemIcon || i == kItemHelp || i == kItemReport) continue;     /* above */
        GetDialogItem(d, numItems + i, &type, &ih, &r);
        if (EmptyRect(&r)) continue;
        if (r.left > 8192) OffsetRect(&r, -16384, 0);
        OffsetRect(&r, 0, by);
        if (r.right == kItemRight || r.right == kItemRightBar)
            r.right = (*h)->bar ? kItemRightBar : kItemRight;
        if (row && r.bottom <= kPaneTop) OffsetRect(&r, 16384, 0);
        SetDialogItem(d, numItems + i, type, ih, &r);
    }
    (*h)->scrolled = row;
}

static void ScrollTo(DialogPtr d, short numItems, CacheStateH h, short row)
{
    ControlHandle bar = (*h)->bar;
    GrafPtr savePort;
    RgnHandle bare;
    Rect r;
    short by;

    if (!bar) return;
    if (row > GetControlMaximum(bar)) row = GetControlMaximum(bar);
    if (row < 0) row = 0;
    by = PaneShift((*h)->scrolled) - PaneShift(row);
    if (!by) return;
    bare = NewRgn();
    if (!bare) return;

    GetPort(&savePort);
    SetPort(d);
    SetControlValue(bar, row);
    PlacePane(d, numItems, h, row);
    r = d->portRect;
    r.top = kPaneTop;
    r.right = (**bar).contrlRect.left;
    ScrollRect(&r, 0, by, bare);
    InvalRgn(bare);
    DisposeRgn(bare);
    BeginUpdate(d);                         /* draw just the part that came into view */
    UpdateDialog(d, d->visRgn);
    DrawLights(d, numItems, h);
    EndUpdate(d);
    SetPort(savePort);
}

/* A click in the scroll bar: follow the mouse until it's let go */
static void ScrollClick(DialogPtr d, short numItems, CacheStateH h, EventRecord *e)
{
    ControlHandle bar = (*h)->bar;
    GrafPtr savePort;
    Point p;
    short part, page, first = 1;
    unsigned long wait = 0;

    if (!bar) return;
    GetPort(&savePort);
    SetPort(d);
    if (e && e->what == mouseDown) { p = e->where; GlobalToLocal(&p); }
    else GetMouse(&p);
    part = TestControl(bar, p);
    page = (d->portRect.bottom - kPaneTop) / 14 - 1;
    if (part == inThumb) {
        if (TrackControl(bar, p, 0))
            ScrollTo(d, numItems, h, GetControlValue(bar));
    } else if (part) {
        do {
            if (!first) GetMouse(&p);
            if (TestControl(bar, p) != part) {
                HiliteControl(bar, 0);
            } else if (first || TickCount() >= wait) {
                HiliteControl(bar, part);
                ScrollTo(d, numItems, h, (*h)->scrolled
                         + (part == inUpButton ? -1 : part == inDownButton ? 1
                          : part == inPageUp ? -page : page));
                wait = TickCount() + (first ? 15 : 6);
            }
            first = 0;
        } while (StillDown());
        HiliteControl(bar, 0);
    }
    SetPort(savePort);
}

static void SetView(DialogPtr d, short numItems, CacheStateH h, short adv)
{
    short type; Handle ih; Rect r;
    GrafPtr savePort;
    Point p;
    short fits, tall = 0;         /* how much of Advanced doesn't fit the screen */
    short bottom = !adv ? kSimpleBottom
                 : kAdvBottom;

    (*h)->advanced = adv;
    GetDialogItem(d, numItems + kItemView, &type, &ih, &r);
    if (ih) SetControlTitle((ControlHandle)ih,
                            (ConstStringPtr)(adv ? "\pSimple" : "\pAdvanced"));

    GetPort(&savePort);
    SetPort(d);
    if ((*h)->bar) {                    /* back to the top, and no scroll bar */
        GetDialogItem(d, numItems + kItemScroll, &type, &ih, &r);
        SetRect(&r, 0, 0, 0, 0);
        SetDialogItem(d, numItems + kItemScroll, type, ih, &r);
        DisposeControl((*h)->bar);
        (*h)->bar = 0;
        PlacePane(d, numItems, h, 0);
    }
    r = d->portRect;
    /* On a screen too short for the full 'nrct' height (SE/30, 512x384) the Finder
       opens a wider window with a grey strip on the right: trim it (new in 1.2b8). */
    if (r.right > kPanelRight) r.right = kPanelRight;
    p.h = r.left; p.v = r.top;
    LocalToGlobal(&p);
    if (adv) {
        (*h)->upBy = MoveUpBy(d, p.v, bottom - r.top, &fits);
        (*h)->upTop = p.v - (*h)->upBy;
        tall = bottom - r.top - fits;
        if (tall > 0) bottom -= tall;
        if ((*h)->upBy) MoveWindow(d, p.h, (*h)->upTop, false);
    }
    SizeWindow(d, r.right - r.left, bottom - r.top, true);
    if (tall > 0) {
        ControlHandle bar;
        Rect b;
        SetRect(&b, r.right - 15, kPaneTop - 1, r.right + 1, bottom + 1);
        bar = NewControl(d, &b, (ConstStringPtr)"\p", true, 0, 0,
                         tall > 22 ? 1 + (tall - 22 + 13) / 14 : 1, scrollBarProc, 0);
        if (bar) {
            (*h)->bar = bar;
            GetDialogItem(d, numItems + kItemScroll, &type, &ih, &r);
            SetDialogItem(d, numItems + kItemScroll, type, ih, &b);
            PlacePane(d, numItems, h, 0);
        }
    }
    if (!adv && (*h)->upBy) {           /* back down, unless it was moved since */
        if (p.v == (*h)->upTop) MoveWindow(d, p.h, p.v + (*h)->upBy, false);
        (*h)->upBy = 0;
    }
    SetPort(savePort);
}

static void FullVerdictText(CacheState *c, Str255 s);

/* Text in the Mac's own Chicago 12 (card name, section headings); the port
   gets its own font back. An empty string just clears the item. */
static void DrawHeading(DialogPtr d, short item, Str255 s, short baseline)
{
    short type; Handle ih; Rect r;
    short f = d->txFont, z = d->txSize; Style st = d->txFace;

    GetDialogItem(d, item, &type, &ih, &r);
    TextFont(systemFont); TextSize(12); TextFace(normal);
    if (StringWidth(s) > r.right - r.left) TruncString(r.right - r.left, s, 0 /* truncEnd */);
    MoveTo(r.left, r.top + baseline);
    DrawString(s);
    TextFont(f); TextSize(z); TextFace(st);
}

/* Help topics of the Quick Check rows (see ShowRowHelp). */
static const signed char kQuickTopic[kQRows]  = { 5, 6, 3, 4, 4, 7, 8 };
#define kTopicCapacity 7        /* Measured capacity: its popup has a graph */

/* A tiny line graph after the label just drawn (the pen is at its end):
   this row opens the capacity graph. */
static void DrawGraphMark(void)
{
    Point p;
    GetPen(&p);
    p.h += 6;
    p.v -= 1;
    MoveTo(p.h, p.v - 8);     LineTo(p.h, p.v);          /* axes */
    LineTo(p.h + 14, p.v);
    MoveTo(p.h + 3, p.v - 6); LineTo(p.h + 7, p.v - 6);  /* fast, then the drop */
    LineTo(p.h + 10, p.v - 3); LineTo(p.h + 13, p.v - 3);
}

static void DrawLights(DialogPtr d, short numItems, CacheStateH h)
{
    GrafPtr savePort;
    short i;
    Str255 st[kSRows], qt[kQRows], ft[kFRows];
    long sd[kSRows], qd[kQRows], fd[kFRows];
    CacheState c = **h;

    GetPort(&savePort);
    SetPort(d);
    PenNormal();

    {   /* the card found */
        short type; Handle ih; Rect r;
        short icon = c.pick ? kPicks[c.pick] : CardIcon(&c);
        RgnHandle in = NewRgn(), out = NewRgn();
        GetDialogItem(d, numItems + kItemIcon, &type, &ih, &r);
        /* clear only what is outside this picture's outline (the last one may
           have been bigger): no flicker */
        if (in && out && IconIDToRgn(in, &r, atNone, icon) == noErr) {
            RectRgn(out, &r);
            DiffRgn(out, in, out);
            EraseRgn(out);
        }
        if (in) DisposeRgn(in);
        if (out) DisposeRgn(out);
        PlotIconID(&r, atNone, ttNone, icon);
        if (c.state != kNotIIci) {      /* small triangle: there is a menu here */
            short x = (r.left + r.right) / 2, k;
            for (k = 0; k < 4; k++) {
                MoveTo(x - 4 + k, r.bottom + 2 + k);
                LineTo(x + 2 - k, r.bottom + 2 + k);
            }
        } else {                        /* drawn while checking: take it away */
            Rect t;
            SetRect(&t, r.left, r.bottom + 2, r.right, r.bottom + 7);
            EraseRect(&t);
        }

        /* "?" in a circle: opens the About box */
        GetDialogItem(d, numItems + kItemHelp, &type, &ih, &r);
        EraseOval(&r);
        FrameOval(&r);
        {   /* draw in the panel's own font, and leave the port's font alone */
            short f = d->txFont, z = d->txSize; Style st = d->txFace;
            TextFace(bold);
            MoveTo(r.left + (r.right - r.left - CharWidth('?')) / 2, r.bottom - 4);
            DrawChar('?');
            TextFont(f); TextSize(z); TextFace(st);
        }
    }
    {   /* caption and card name, level with the picture */
        short type; Handle ih; Rect r; Str255 cap, name;
        CardTitle(&c, cap, name);
        GetDialogItem(d, numItems + kItemTitle, &type, &ih, &r);
        EraseRect(&r);
        MoveTo(r.left, r.top + 10);
        DrawString(cap);
        DrawHeading(d, numItems + kItemTitle, name, 27);
    }
    SimpleRows(&c, st, sd);
    PaintLight(d, numItems, kItemLight, QuickColor(&c));
    {
        Str255 v;
        QuickVerdictText(&c, v);
        DrawVerdict(d, numItems, kItemStatus, v);
        if (c.advanced) {
            FullVerdictText(&c, v);
            DrawVerdict(d, numItems, kItemStatus2, v);
        }
    }
    for (i = 0; i < kSRows; i++) {
        DotOrBlank(d, numItems, kItemSDot + i, sd[i], st[i]);
        DrawRow(d, numItems, kItemSRow + i, st[i]);
    }

    if (c.advanced) {
        Str255 head;
        PSetC(head, "Quick Check \xD1 Diagnostics");
        DrawHeading(d, numItems + kItemQHead, head, 12);
        PSetC(head, "Full Test \xD1 Cache Memory");
        DrawHeading(d, numItems + kItemFHead, head, 12);
        QuickRows(&c, qt, qd);
        FullRows(&c, ft, fd);
        for (i = 0; i < kQRows; i++) {
            DotOrBlank(d, numItems, QDotItem(i), qd[i], qt[i]);
            DrawRow(d, numItems, QRowItem(i), qt[i]);
            if (kQuickTopic[i] == kTopicCapacity && c.sweepN > 1) DrawGraphMark();
        }
        PaintLight(d, numItems, kItemLight2, FullColor(FullVerdict(&c)));
        for (i = 0; i < kFRows; i++) {
            DotOrBlank(d, numItems, kItemFDot + i, fd[i], ft[i]);
            DrawRow(d, numItems, kItemFRow + i, ft[i]);
        }
        {   /* between the simple part and the rest: a thick line, edge to edge */
            Rect line = d->portRect;
            line.top = kPaneTop - 2;  line.bottom = kPaneTop;
            PaintRect(&line);
        }
        i = 296 - PaneShift(c.scrolled);
        if (i > kPaneTop) { MoveTo(100, i);  LineTo(c.bar ? kItemRightBar : kItemRight, i); }
    }
#ifdef kShowAllIcons    /* emulator test builds: every card picture in a row */
    for (i = kIconUnknown; i <= kIconCrossed; i++) {
        Rect q;
        short k = i - kIconUnknown;
        SetRect(&q, 110 + 38 * (k % 8), 70 + 34 * (k / 8), 142 + 38 * (k % 8), 102 + 34 * (k / 8));
        PlotIconID(&q, atNone, ttNone, i);
    }
#endif
    SetPort(savePort);
}

/* Which 8-bit byte lanes the failing bits are in: "bits 8-15 + 24-31".
   The Apple card's 32-bit data path is four byte-wide SRAMs, so a lane
   points at one chip. */
static void LaneText(Str255 s, unsigned long diff)
{
    short l, first = 1;
    if ((diff & 0xFFUL) && (diff & 0xFF00UL) && (diff & 0xFF0000UL) && (diff & 0xFF000000UL)) {
        PCatC(s, "bits 0-31");
        return;
    }
    PCatC(s, "bits ");
    for (l = 0; l < 4; l++)
        if (diff & (0xFFUL << (8 * l))) {
            if (!first) PCatC(s, " + ");
            PCatNum(s, 8 * l);
            PCatC(s, "-");
            PCatNum(s, 8 * l + 7);
            first = 0;
        }
}

/* " (128 passes)" after an extended run; " (stopped at 37)" if clicked off */
static void PassCount(Str255 s, CacheState *c)
{
    if (c->passesDone <= 1 && !c->extStopped) return;
    PCatC(s, c->extStopped ? " (stopped at " : " (");
    PCatNum(s, c->passesDone);
    PCatC(s, c->extStopped ? ")" : " passes)");
}

static void FailVerdict(Str255 s, CacheState *c)
{
    switch (c->card) {
        case kCardDataBits:
            PSetC(s, "Data chips FAILED: ");
            LaneText(s, ~c->dMask);
            break;
        case kCardDataFail:
            PSetC(s, "Data chips FAILED: ");
            LaneText(s, (c->failGot ^ c->failWant) & c->dMask);
            break;
        case kCardTagFail:
            PSetC(s, "Tag chips FAILED: ");
            LaneText(s, (c->failGot ^ c->failWant) & c->tMask);
            break;
        default:
            PSetC(s, "Tag chips FAILED");
            break;
    }
    if (c->failPass > 1) {
        PCatC(s, ", pass ");
        PCatNum(s, c->failPass);
    }
}

/* Full Test verdict: are the card's memory chips healthy? */
static void FullVerdictText(CacheState *c, Str255 s)
{
    switch (FullVerdict(c)) {
        case kFullRunning:     PSetC(s, "Testing the card's chips\xC9"); break;
        case kFullUnavailable: PSetC(s, "Not for accelerators (Apple cards only)"); break;
        case kFullEmptySlot:   PSetC(s, "No Apple test window - not run"); break;
        case kFullVM:          PSetC(s, "Turn off Virtual Memory to test the card"); break;
        case kFullNoCard:      PSetC(s, "No card RAM found at the test address"); break;
        case kFullNoRAM:       PSetC(s, "Card answers, but its RAM stores nothing"); break;
        case kFullNoAccess:    PSetC(s, "Card works; it has no chip-test access"); break;
        case kFullFailed:      FailVerdict(s, c); break;
        case kFullPass:
            PSetC(s, "All memory tests passed");
            PassCount(s, c);
            break;
        case kFullPassTagUnconfirmed: PSetC(s, "Chips pass; layout isn't Apple's 32K card"); break;
        case kFullNotSafe:
            PSetC(s, c->card == kCardNoVMInfo ? "Can't confirm VM is off - not run"
                   : c->card == kCardNoLock   ? "Couldn't set up the safety lock - not run"
                                             : "Cache not confirmed off - not run");
            break;
        case kFullLeftOff:     PSetC(s, "Flush failed, cache left OFF - restart now"); break;
        default:
            PSetC(s, c->state == kNotTested ? "Waiting\xC9"
                   : c->state == kNotIIci || TimingOnly(c) ? "Not run - IIci only"
                   : c->userMode            ? "Turn off Virtual Memory to test the card"
                                           : "Not run yet: click Run All Tests");
            break;
    }
}

static void ShowResults(DialogPtr d, short numItems, CacheStateH h)
{
    GrafPtr savePort;

    GetPort(&savePort);
    SetPort(d);

    DrawLights(d, numItems, h);          /* every item is a user item */
    SetPort(savePort);
}

/* About box: name, version (from our 'vers' 1 resource, so it matches
   Get Info) and the date this code was compiled. It opens short; "More"
   shows the help text below (DITL -4063 has the layout). */
#define kAboutDialog (-4063)
enum {
    kAboutOK = 1, kAboutName = 3, kAboutMore = 7,
    kAboutFirst = 8, kAboutHead1 = 8, kAboutHead2 = 10, kAboutHead3 = 12,
    kAboutKey = 13, kAboutLast = 13,    /* 8..13 appear with "More" */
    kAboutShortH = 118,         /* window height before "More" */
    kAboutTallH  = 312          /* after: OK moves down by the difference */
};

/* Draws the About box's headings (Chicago 12) and its colour key, with the
   same lights as the panel. */
static pascal void AboutDraw(WindowPtr w, short item)
{
    static const struct { long col; const char *text; } key[5] = {
        { greenColor,  "Good" }, { redColor, "Problem found" },
        { yellowColor, "Unclear or partial" }, { blueColor, "Accelerator" },
        { whiteColor,  "Not tested, or information" }
    };
    DialogPtr d = (DialogPtr)w;
    short type, i; Handle ih; Rect r; Str255 s;

    if (item != kAboutKey) {
        PSetC(s, item == kAboutName  ? "IIci Cache Check"
               : item == kAboutHead1 ? "Using Cache Check"
               : item == kAboutHead2 ? "Extended Testing"
               : MonoScreen()        ? "Indicator Symbols"
                                     : "Indicator Colors");
        DrawHeading(d, item, s, 12);
        return;
    }
    GetDialogItem(d, item, &type, &ih, &r);
    for (i = 0; i < 5; i++) {
        Rect o;
        o.left = r.left + (i < 3 ? 0 : 150); o.right = o.left + 10;
        o.top = r.top + 2 + 15 * (i % 3);    o.bottom = o.top + 10;
        DrawLamp(&o, key[i].col);
        PSetC(s, key[i].text);
        MoveTo(o.right + 6, o.bottom - 1);
        DrawString(s);
    }
}

static void AboutExpand(DialogPtr d)
{
    short type;
    Handle ih;
    Rect r;

    HideDialogItem(d, kAboutMore);
    GetDialogItem(d, kAboutOK, &type, &ih, &r);
    OffsetRect(&r, 0, kAboutTallH - kAboutShortH);
    SetDialogItem(d, kAboutOK, type, ih, &r);
    MoveControl((ControlHandle)ih, r.left, r.top);
    for (type = kAboutFirst; type <= kAboutLast; type++) ShowDialogItem(d, type);
    SizeWindow(d, d->portRect.right - d->portRect.left, kAboutTallH, false);
    SetPort(d);
    EraseRect(&d->portRect);    /* old OK outline and More button */
    InvalRect(&d->portRect);    /* ModalDialog redraws every item */
}

static void ShowAbout(void)
{
    Str255 ver, built, none;
    Handle vh = Get1Resource('vers', 1);
    DialogPtr d;
    GrafPtr savePort;
    Rect sr;
    short item, w, room;

    PSetC(ver, "?");
    if (vh && *vh) {
        unsigned char *p = (unsigned char *)*vh + 6;      /* short version string */
        BlockMove(p, ver, p[0] + 1);
    }
    PSetC(built, __DATE__);                               /* e.g. "Nov 28 2026" */
    none[0] = 0;
    ParamText(ver, built, none, none);

    d = GetNewDialog(kAboutDialog, 0, (WindowPtr)-1);
    if (!d)
        return;
    GetPort(&savePort);
    SetPort(d);
    TextFont(3 /* Geneva */); TextSize(9);   /* body text; the headings are drawn */
    {
        static const short drawn[5] = { kAboutName, kAboutHead1, kAboutHead2, kAboutHead3, kAboutKey };
        short type, i; Handle ih; Rect r;
        for (i = 0; i < 5; i++) {
            GetDialogItem(d, drawn[i], &type, &ih, &r);
            SetDialogItem(d, drawn[i], type, (Handle)AboutDraw, &r);
        }
        for (i = kAboutFirst; i <= kAboutLast; i++) HideDialogItem(d, i);
    }
#ifdef ABOUT_EXPANDED           /* emulator test builds: open with More pressed */
    AboutExpand(d);
#endif
    /* centred across, and placed so the tall version fits below the menu bar
       (a third of the spare height above it, like an alert) */
    MainScreen(&sr);
    w = d->portRect.right - d->portRect.left;
    room = sr.bottom - sr.top - GetMBarHeight() - kAboutTallH;
    MoveWindow(d, sr.left + (sr.right - sr.left - w) / 2,
               sr.top + GetMBarHeight() + (room > 30 ? room / 3 : 10), false);
    SetDialogDefaultItem(d, kAboutOK);
    ShowWindow(d);
    InitCursor();
    do {
        ModalDialog(0, &item);
        if (item == kAboutMore)
            AboutExpand(d);
    } while (item != kAboutOK);
    DisposeDialog(d);
    SetPort(savePort);
}

/* Row details: clicking a row (or its dot) explains it. Topics index
   'STR#' -4062: entry 2n+1 = what topic n checks, 2n+2 = what the other
   answers mean. Every popup ends with a one-line colour summary. */
#define kInfoDialog (-4062)
#define kRowStrings (-4062)
static const signed char kSimpleTopic[kSRows] = { 0, 1, 2, 3, 4 };
static const signed char kFullTopic[kFRows]   = { 9, 10 };

/* The help popup. Its height follows its text: a heading, what it means,
   optional advice, and a light with one line saying what its colour means. */
enum { kInfoOK = 1, kInfoHead, kInfoWhat, kInfoAdvice, kInfoLight, kInfoGraph };
#define kNoColour (-1L)
#define kGraphH   150           /* the capacity graph's height */
static Str255 gInfoHead;        /* for InfoDraw, while a popup is open */
static long   gInfoColour;
static CacheState *gInfoGraph;  /* non-zero: this popup shows the capacity graph */

/* Is the cache-off time a true baseline? Not if the cache ignores the switch
   or the System can't work it: then it was never off. */
static Boolean BaselineOK(CacheState *c)
{
    if (TimingOnly(c) && !SiTimed(c)) return false;
    return c->sweepOffUs && c->hwSupport && !IgnoresSwitch(c);
}

/* The capacity sweep as a line: read speed for each block size with the cache
   on, over a grey area as high as the speed with the cache off. Showing speed
   with a no-cache level follows David Cook's graphs (68kMLA, 2022-2023). */
static void DrawGraph(CacheState *c, Rect *box)
{
    static const Pattern dots = { { 0x88, 0, 0x22, 0, 0x88, 0, 0x22, 0 } };
    static const Pattern rule = { { 0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88, 0x88 } };
    static const short steps[] = { 50, 100, 200, 500, 1000, 2000, 5000, 10000 };
    Boolean mono = MonoScreen(), baseOK = BaselineOK(c);
    long v[9], off = 0, top = 0, step = 10000, k;
    short i, n = c->sweepN, x[9], y, x0 = box->left + 24, x1 = box->right,
          y0 = box->bottom - 16, y1 = box->top + 18, hgt = y0 - y1;
    Str255 s;
    Rect r;

    if (n > 9) n = 9;
    if (n < 2) return;
    /* million reads a second, x100 */
    for (i = 0; i < n; i++) {
        v[i] = c->sweepUs[i] ? (long)(kSweepReads * 100UL / c->sweepUs[i]) : 0;
        if (v[i] > top) top = v[i];
        x[i] = x0 + 16 + (short)((long)(x1 - x0 - 32) * i / (n - 1));
    }
    if (baseOK) off = (long)(kSweepReads * 100UL / c->sweepOffUs);
    if (off > top) top = off;
    for (i = 0; i < 8; i++)
        if (top <= steps[i] * 4L) { step = steps[i]; break; }
    top += top / 10 + 1;                        /* headroom above the line */
#define GY(val) (y0 - (short)((long)(val) * hgt / top))

    EraseRect(box);
    PSetC(s, "million reads a second");
    MoveTo(box->left, box->top + 9);
    DrawString(s);

    /* rules and their numbers; the grey area covers the lower ones */
    for (k = 0; k <= top; k += step) {
        y = GY(k);
        s[0] = 0;
        if (step % 100) {                       /* 0.5, 1.5 ... */
            PCatNum(s, k / 100); PCatC(s, "."); PCatNum(s, (k % 100) / 10);
        } else PCatNum(s, k / 100);
        MoveTo(x0 - 5 - StringWidth(s), y + 4);
        DrawString(s);
        if (k) {
            SetRect(&r, x0, y, x1, y + 1);
            FillRect(&r, &rule);
        }
    }
    if (baseOK) {
        y = GY(off);
        SetRect(&r, x0, y, x1, y0);
        if (mono) FillRect(&r, &dots);
        else {
            RGBColor grey = { 0xDDDD, 0xDDDD, 0xDDDD };
            RGBForeColor(&grey);                /* the popup has a 'dctb' */
            PaintRect(&r);
            ForeColor(blackColor);
        }
        MoveTo(x0, y); LineTo(x1 - 1, y);
        if (y0 - y >= 18) {
            PSetC(s, "cache off");
            SetRect(&r, x0 + 6, y0 - 15, x0 + 10 + StringWidth(s), y0 - 3);
            if (mono) EraseRect(&r);            /* keep it readable on the dots */
            MoveTo(r.left + 2, r.bottom - 3);
            DrawString(s);
        }
    }
    MoveTo(x0, y1); LineTo(x0, y0); LineTo(x1 - 1, y0);

    for (i = 0; i < n; i++) {
        s[0] = 0;
        PCatNum(s, 1L << i); PCatC(s, "K");
        MoveTo(x[i] - StringWidth(s) / 2, y0 + 12);
        DrawString(s);
    }

    /* the line, with a square at every measured size */
    if (!mono && c->sizeKB > 0) ForeColor(greenColor);
    PenSize(2, 2);
    for (i = 0; i < n; i++) {
        y = GY(v[i]);
        if (i) LineTo(x[i] - 1, y - 1); else MoveTo(x[i] - 1, y - 1);
    }
    PenNormal();
    for (i = 0; i < n; i++) {
        y = GY(v[i]);
        SetRect(&r, x[i] - 3, y - 3, x[i] + 3, y + 3);
        PaintRect(&r);
    }
    ForeColor(blackColor);
#undef GY
}

/* What the graph shows, in words that fit this result. */
static void GraphText(CacheState *c, Str255 s)
{
    Boolean baseOK = BaselineOK(c);

    PSetC(s, TimingOnly(c) && !SiTimed(c) ? "The line is read speed for blocks of each size. "
                           : "The line is read speed with the cache on, for blocks of each size. ");
    if (c->sizeKB > 0) {
        short i = 0;
        while ((1 << i) < c->sizeKB) i++;
        PCatC(s, "It drops after "); PCatNum(s, c->sizeKB);
        PCatC(s, "K, the last block that fits. ");
        if (baseOK) {
            PCatC(s, "Above the grey is what the cache adds.");
            if (i + 1 < c->sweepN && c->sweepUs[i + 1] > c->sweepOffUs + c->sweepOffUs / 20)
                PCatC(s, " Below it, a block too big for the cache reads slower than with the cache off.");
        }
    } else if (c->sizeKB == kStepUnclear) {
        PCatC(s, "It dips without one clean drop that lasts, so no size was found. Run the test again.");
    } else {
        PCatC(s, "It never drops, so no size was found.");
        if (baseOK && c->ratio100 < kAbsentRatio)
            PCatC(s, " It stays level with the grey, so nothing is speeding up reads.");
    }
    if (TimingOnly(c) && !SiTimed(c))
        PCatC(s, IIsi(c) ? " No grey level: the cache wasn't switched off."
                         : " No grey level: the cache is only switched off on a IIci.");
    else if (!baseOK)
        PCatC(s, c->hwSupport ? " No grey level: the cache stayed on when switched off."
                              : " No grey level: this System can't switch the cache off.");
}

static pascal void InfoDraw(WindowPtr w, short item)
{
    DialogPtr d = (DialogPtr)w;
    short type; Handle ih; Rect r, o; Str255 s;

    GetDialogItem(d, item, &type, &ih, &r);
    if (item == kInfoGraph) {
        if (gInfoGraph) DrawGraph(gInfoGraph, &r);
        return;
    }
    if (item == kInfoHead) {
        short f = d->txFont, z = d->txSize;
        TextFont(systemFont); TextSize(12);
        TETextBox((Ptr)(gInfoHead + 1), gInfoHead[0], &r, teFlushDefault);
        TextFont(f); TextSize(z);
        return;
    }
    if (gInfoColour == kNoColour) return;
    o.left = r.left; o.right = o.left + 10;
    o.top = r.top + 1; o.bottom = o.top + 10;
    DrawLamp(&o, gInfoColour);
    if (MonoScreen())                       /* name the shape, not a colour */
        PSetC(s, gInfoColour == greenColor  ? "Solid: this check passed."
               : gInfoColour == redColor    ? "X: a problem was found."
               : gInfoColour == yellowColor ? "Half: unclear or partial; see above."
               : gInfoColour == blueColor   ? "Striped: an accelerator, not a cache card."
                                            : "Empty: not tested, or for information only.");
    else PSetC(s, gInfoColour == greenColor  ? "Green: this check passed."
           : gInfoColour == redColor    ? "Red: a problem was found."
           : gInfoColour == yellowColor ? "Yellow: unclear or partial; see above."
           : gInfoColour == blueColor   ? "Blue: an accelerator, not a cache card."
                                        : "White: not tested, or for information only.");
    MoveTo(o.right + 6, o.bottom - 1);
    DrawString(s);
}

/* Height of s wrapped to width, in the current port's font. */
static short TextHeight(Str255 s, short width)
{
    Rect r;
    TEHandle te;
    short hgt;

    if (!s[0]) return 0;
    SetRect(&r, 0, 0, width, 1000);
    te = TENew(&r, &r);
    if (!te) return 64;
    TESetText((Ptr)(s + 1), s[0], te);
    hgt = (*te)->nLines * (*te)->lineHeight;
    TEDispose(te);
    return hgt;
}

static void ShowInfo(Str255 head, Str255 what, Str255 advice, long colour)
{
    DialogPtr d = GetNewDialog(kInfoDialog, 0, (WindowPtr)-1);
    GrafPtr savePort;
    Rect r, sr;
    short type, y, w, k, hgt, left = 16, right, item;
    Handle ih;

    if (!d) { SysBeep(1); return; }
    GetPort(&savePort);
    SetPort(d);
    BlockMove(head, gInfoHead, head[0] + 1);
    gInfoColour = colour;
    w = d->portRect.right - d->portRect.left;
    right = w - left;
    y = 14;
    for (k = kInfoHead; k <= kInfoLight; k++) {
        if (k == kInfoHead) { TextFont(systemFont); TextSize(12); hgt = TextHeight(gInfoHead, right - left); }
        else if (k == kInfoWhat)   hgt = TextHeight(what, right - left);
        else if (k == kInfoAdvice) hgt = TextHeight(advice, right - left);
        else                       hgt = colour == kNoColour ? 0 : 12;
        if (k == kInfoHead) { TextFont(3 /* Geneva */); TextSize(9); }
        GetDialogItem(d, k, &type, &ih, &r);
        if (k == kInfoWhat)   SetDialogItemText(ih, what);
        if (k == kInfoAdvice) SetDialogItemText(ih, advice);
        SetRect(&r, left, y, right, y + hgt);
        SetDialogItem(d, k, type, (k == kInfoHead || k == kInfoLight) ? (Handle)InfoDraw : ih, &r);
        if (hgt) y += hgt + 8;
        if (k == kInfoHead && gInfoGraph) {     /* the graph sits under the heading */
            GetDialogItem(d, kInfoGraph, &type, &ih, &r);
            SetRect(&r, left, y, right, y + kGraphH);
            SetDialogItem(d, kInfoGraph, type, (Handle)InfoDraw, &r);
            y += kGraphH + 8;
        }
    }
    y += 4;
    GetDialogItem(d, kInfoOK, &type, &ih, &r);
    OffsetRect(&r, 0, y - r.top);
    SetDialogItem(d, kInfoOK, type, ih, &r);
    MoveControl((ControlHandle)ih, r.left, r.top);
    y = r.bottom + 12;
    SizeWindow(d, w, y, false);
    MainScreen(&sr);
    MoveWindow(d, sr.left + (sr.right - sr.left - w) / 2,
               sr.top + GetMBarHeight() + (sr.bottom - sr.top - GetMBarHeight() - y) / 3, false);
    SetDialogDefaultItem(d, kInfoOK);
    ShowWindow(d);
    InitCursor();
    do ModalDialog(0, &item); while (item != kInfoOK);
    DisposeDialog(d);
    SetPort(savePort);
}

/* Which row an item belongs to: 0 = simple, 1 = quick, 2 = full; -1 = none. */
static short RowOfItem(short it, short *row)
{
    short i;
    if (it >= kItemSRow && it < kItemSRow + kSRows) { *row = it - kItemSRow; return 0; }
    if (it >= kItemSDot && it < kItemSDot + kSRows) { *row = it - kItemSDot; return 0; }
    for (i = 0; i < kQRows; i++)
        if (it == QRowItem(i) || it == QDotItem(i)) { *row = i; return 1; }
    if (it >= kItemFRow && it < kItemFRow + kFRows) { *row = it - kItemFRow; return 2; }
    if (it >= kItemFDot && it < kItemFDot + kFRows) { *row = it - kItemFDot; return 2; }
    return -1;
}

/* Row help on a Mac that isn't a IIci, where the usual text doesn't apply. */
static void OtherMacHelp(CacheState *c, short sec, short row, Str255 what, Str255 advice)
{
    advice[0] = 0;
    if (IIsi(c) && sec == 0 && row == 0)
        PSetC(what, "The model the System reports. A IIsi takes a IIci cache card through an adapter, so this is experimental. Opening the panel only times memory. Run Quick Test also switches the cache with Apple's System calls. Nothing is written to a card.");
    else if (IIsi(c) && ((sec == 0 && row == 3) || (sec == 1 && row == 2)))
        PSetC(what, "Apple's System calls switch the cache through bit 0 of the RBV chip; on a IIsi the adapter acts on it. Run Quick Test turns the cache on and off, then puts it back as timing found it. If it was off, something has to turn it on at startup.");
    else if (SiTimed(c) && sec == 1 && row < 2)
        PSetC(what, row == 0 ? "Apple set aside two addresses for testing a cache card: its data and its tags. Both were read, never written. Some cards don't answer there."
                             : "An address DayStar's software reads to find its cards. It was read, never written. Apple's card doesn't answer there.");
    else if (SiTimed(c) && ((sec == 0 && row == 4) || (sec == 1 && (row == 3 || row == 4))))
        PSetC(what, "The same reads from an 8K block, timed with the cache on and then off. Level times mean no cache, or an adapter that doesn't pass on the switch.");
    else if (sec == 0 && row == 0)
        PSetC(what, "The model the System reports. This isn't a IIci, so the panel only times reads of its own memory. It doesn't touch the cache hardware or write to a card.");
    else if (sec == 0 && row == 1)
        PSetC(what, "The CPU type and its clock, measured with a timed loop. If it is well above the speed this model was sold with, that speed is shown too: an accelerator or a faster clock crystal. Timing can't say which.");
    else if (sec == 0 && row == 2 && BuiltInCache(c))
        PSetC(what, "Found by timing alone: after this block size, all reads are at least 30% slower. The size matches the 32 KB cache built into the IIfx's logic board; timing can't prove it is that one.");
    else if (sec == 0 && row == 2)
        PSetC(what, "Found by timing alone: is there a block size after which all reads are at least 30% slower? It can't tell a built-in cache from a card, and a cache that is switched off looks like no cache.");
    else if (sec == 0 && row == 3)
        PSetC(what, "Worked out from the timing: a cache that speeds up reads must be on. If none is seen, it may be missing or switched off. The cache switch itself is only read on a IIci.");
    else if (sec == 0 && row == 4)
        PSetC(what, "How much faster the biggest block that fits in the cache reads than the biggest block timed. It compares block sizes, not cache on and off, so it isn't the IIci's speed-up figure.");
    else if (sec == 1 && row == 6)
        PSetC(what, "Writes known values to memory and reads them back, to catch a cache that returns wrong data.");
    else
        PSetC(what, "Not run on this Mac. It uses addresses, registers or System calls that the panel only knows on the IIci.");
}

static void ShowRowHelp(CacheStateH h, short it)
{
    Str255 txt[kQRows > kSRows ? kQRows : kSRows], head, what, advice;
    long dot[kQRows > kSRows ? kQRows : kSRows];
    CacheState c = **h;
    short row = 0, sec = RowOfItem(it, &row), topic, i;
    unsigned char *t;

    if (sec < 0 || (sec > 0 && !c.advanced)) return;
    if (sec == 0)      { SimpleRows(&c, txt, dot); topic = kSimpleTopic[row]; }
    else if (sec == 1) { QuickRows(&c, txt, dot);  topic = kQuickTopic[row]; }
    else               { FullRows(&c, txt, dot);   topic = kFullTopic[row]; }
    t = txt[row];
    if (!HasTab(t)) return;                 /* blank, or an instruction */

    /* "Label: value" */
    head[0] = 0;
    for (i = 1; i <= t[0] && head[0] < 200; i++) {
        if (t[i] == '\t') { head[++head[0]] = ':'; head[++head[0]] = ' '; }
        else head[++head[0]] = t[i];
    }

    /* what the other answers mean, only when it isn't green */
    GetIndString(what, kRowStrings, topic * 2 + 1);
    advice[0] = 0;
    if (dot[row] != greenColor) GetIndString(advice, kRowStrings, topic * 2 + 2);
    if (topic == kTopicCapacity && c.sweepN > 1) {
        GraphText(&c, what);                    /* explains the graph instead */
        advice[0] = 0;
        gInfoGraph = &c;
    }
    else if (TimingOnly(&c)) OtherMacHelp(&c, sec, row, what, advice);
    ShowInfo(head, what, advice, dot[row]);
    gInfoGraph = 0;
}

static const char *ColourName(long col)
{
    if (col == greenColor)  return "green";
    if (col == redColor)    return "red";
    if (col == yellowColor) return "yellow";
    if (col == blueColor)   return "blue";
    return "white";
}

/* Big light clicked: a summary. ^0 = the verdict shown beside the light,
   ^1 = how the light is decided ('STR#' -4062 entries 23/24), ^2 = the rows
   that aren't green (built from the rows on screen), then the colour line. */
static void ShowLightHelp(CacheStateH h, DialogPtr d, short numItems, short it)
{
    Str255 txt[kQRows > kSRows ? kQRows : kSRows], head, what, sum;
    long dot[kQRows > kSRows ? kQRows : kSRows], col;
    CacheState c = **h;
    short n, i, k, listed = 0;
    Boolean full = (it == kItemLight2);

    if (c.state == kNotTested || c.cardPending) return;
    if (full && !c.advanced) return;
    if (full) { FullRows(&c, txt, dot); n = kFRows; col = FullColor(FullVerdict(&c)); }
    else      { SimpleRows(&c, txt, dot); n = kSRows; col = QuickColor(&c); }

    PSetC(head, full ? "Full Test: " : "Quick Check: ");
    {
        Str255 v;
        if (full) FullVerdictText(&c, v); else QuickVerdictText(&c, v);
        for (i = 1; i <= v[0] && head[0] < 250; i++) head[++head[0]] = v[i];
    }
    GetIndString(what, kRowStrings, full ? 24 : 23);
    if (IIsi(&c) && TimingOnly(&c) && !full)
        PSetC(what, "Experimental on a IIsi. Green: the timing shows a cache. White: it doesn't; the cache may be missing or switched off. Yellow: the times don't add up; run it again. Red: wrong data, or the cache didn't switch back on.");
    else if (TimingOnly(&c))
        PSetC(what, full ? "The chip test writes to an Apple IIci cache card, so it only runs on a IIci."
                         : "This Mac isn't a IIci, so the panel only times reads of its own memory. Green: the timing shows a cache. White: it doesn't; the cache may be missing or switched off. Yellow: the times don't add up; run it again.");

    /* the findings themselves, one line each; instructions as they stand */
    sum[0] = 0;
    for (i = 0; i < n; i++) {
        unsigned char *t = txt[i];
        if (t[0] == 0) continue;
        if (!HasTab(t)) {
            for (k = 1; k <= t[0] && sum[0] < 254; k++) sum[++sum[0]] = t[k];
            PCatC(sum, " ");
            listed = -1;
            continue;
        }
        /* list problems only: white rows are "not tested / for information" */
        if (dot[i] == greenColor || dot[i] == whiteColor) continue;
        PCatC(sum, "\xA5 ");                                  /* bullet */
        for (k = 1; k <= t[0] && sum[0] < 250; k++) {
            if (t[k] == '\t') PCatC(sum, " \xD1 ");
            else sum[++sum[0]] = t[k];
        }
        PCatC(sum, "\r");
        listed++;
    }
    if (listed > 0)                  PCatC(sum, "Click a row for details.");
    else if (listed < 0)             ;
    else if (col == greenColor)      PCatC(sum, "All rows passed.");
    else if (col == whiteColor)      PCatC(sum, "Nothing failed; the line beside the light says why it wasn't tested.");
    else                             PCatC(sum, "The line beside the light says why.");
    ShowInfo(head, what, sum, col);
}

/* The Run button says what it will run in the view shown.
   Holding Option in Advanced turns "Run All Tests" into "Test x128", the
   extended chip test an Option-click starts (the classic Mac way to show
   what Option will do). Where the chip test can't run (not a IIci, an accelerator,
   an empty slot, VM on) it stays "Run Quick Test", and the Option hint goes (new in
   1.2.1). Changed only when the state flips. */
/* Is Option down right now? Read the keyboard itself: the null events
   the Control Panel hands a cdev don't reliably carry live modifiers. */
static Boolean OptionDown(void)
{
    uint8_t km[16];
#ifdef FORCE_OPTION                 /* emulator test builds: as if Option were held */
    return 1;
#endif
    GetKeys(km);
    return (km[0x3A >> 3] & (1 << (0x3A & 7))) != 0;   /* key code $3A */
}

static void UpdateRunTitle(DialogPtr d, short numItems, CacheStateH h, EventRecord *e)
{
    (void)e;
    static const char *const titles[3] = { "Run Quick Test", "Run All Tests", "Test x128" };
    short tested = (*h)->state != kNotTested, offer = ChipTestOffered(*h);
    short want = !(*h)->advanced ? 0
               : !tested         ? (*h)->optShown       /* a test is about to run: wait for it */
               : !offer          ? 0 : OptionDown() ? 2 : 1;
    short type; Handle ih; Rect r; Str255 t;

    if (tested && (*h)->hintCut != !offer) {
        (*h)->hintCut = !offer;
        GetDialogItem(d, numItems + kItemFNote, &type, &ih, &r);
        PSetC(t, offer ? "Click a result for details. Hold Option for extended testing."
                       : "Click a result for details.");
        if (ih) SetDialogItemText(ih, t);
    }
    if (want == (*h)->optShown) return;
    (*h)->optShown = want;
    GetDialogItem(d, numItems + kItemTest, &type, &ih, &r);
    PSetC(t, titles[want]);
    if (ih) SetControlTitle((ControlHandle)ih, t);
}

/* ---- Copy Report: every row plus the raw numbers, as text ---- */

/* Pascal string into the buffer; a row's tab becomes ": " */
static void RAddP(Ptr buf, long *n, const unsigned char *p)
{
    short i;
    for (i = 1; i <= p[0] && *n < 3990; i++) {
        if (p[i] == '\t') { buf[(*n)++] = ':'; buf[(*n)++] = ' '; }
        else buf[(*n)++] = (char)p[i];
    }
}
static void RAddC(Ptr buf, long *n, const char *c)
{
    while (*c && *n < 3990) buf[(*n)++] = *c++;
}
static void RLine(Ptr buf, long *n) { if (*n < 3998) buf[(*n)++] = '\r'; }

static void RRows(Ptr buf, long *n, Str255 *txt, long *dot, short rows)
{
    short i;
    for (i = 0; i < rows; i++) {
        if (txt[i][0] == 0) continue;
        RAddC(buf, n, "  ");
        RAddP(buf, n, txt[i]);
        if (HasTab(txt[i])) {
            RAddC(buf, n, " [");
            RAddC(buf, n, ColourName(dot[i]));
            RAddC(buf, n, "]");
        }
        RLine(buf, n);
    }
}


static void CopyReport(CacheStateH h, DialogPtr d, short numItems)
{
    Str255 txt[kQRows > kSRows ? kQRows : kSRows], s;
    long dot[kQRows > kSRows ? kQRows : kSRows], n = 0, v;
    CacheState c = **h;
    Handle vh = Get1Resource('vers', 1);
    Ptr buf = NewPtr(4000);
    short i;

    if (!buf) { SysBeep(1); return; }
    RAddC(buf, &n, "IIci Cache Check ");
    if (vh && *vh) { unsigned char *p = (unsigned char *)*vh + 6; BlockMove(p, s, p[0] + 1); RAddP(buf, &n, s); }
    RAddC(buf, &n, " report");
    RLine(buf, &n);
    {   /* when: the Mac's clock, in the Mac's own date and time format */
        unsigned long secs;
        GetDateTime(&secs);
        IUDateString((long)secs, longDate, s);
        RAddP(buf, &n, s);
        RAddC(buf, &n, ", ");
        IUTimeString((long)secs, false, s);
        RAddP(buf, &n, s);
        RLine(buf, &n);
    }
    if (Gestalt('sysv', &v) == noErr) {
        PSetC(s, "System ");
        PCatNum(s, ((v >> 12) & 15) * 10 + ((v >> 8) & 15));
        PCatC(s, "."); PCatNum(s, (v >> 4) & 15);
        if (v & 15) { PCatC(s, "."); PCatNum(s, v & 15); }
        RAddP(buf, &n, s);
    }
    if (Gestalt(gestaltAddressingModeAttr, &v) == noErr)
        RAddC(buf, &n, (v & (1L << gestalt32BitAddressing)) ? ", 32-bit addressing" : ", 24-bit addressing");
    if (Gestalt(gestaltVMAttr, &v) == noErr) RAddC(buf, &n, (v & 1) ? ", VM on" : ", VM off");
    if (Gestalt(gestaltPhysicalRAMSize, &v) == noErr) {
        PSetC(s, ", ");
        PCatNum(s, (v + (512L * 1024)) / (1024L * 1024));
        PCatC(s, " MB RAM");
        RAddP(buf, &n, s);
    }
    RLine(buf, &n);
    if (c.state == kNotTested) { RAddC(buf, &n, "(not tested yet)"); RLine(buf, &n); }

    RLine(buf, &n);
    RAddC(buf, &n, "Quick Check: "); QuickVerdictText(&c, s); RAddP(buf, &n, s); RLine(buf, &n);
    SimpleRows(&c, txt, dot); RRows(buf, &n, txt, dot, kSRows);
    RAddC(buf, &n, "Each test:"); RLine(buf, &n);
    QuickRows(&c, txt, dot);  RRows(buf, &n, txt, dot, kQRows);
    if (c.advanced || c.card != kCardNotRun) {
        RAddC(buf, &n, "Full Test: "); FullVerdictText(&c, s); RAddP(buf, &n, s); RLine(buf, &n);
        FullRows(&c, txt, dot); RRows(buf, &n, txt, dot, kFRows);
    }

    RLine(buf, &n);
    RAddC(buf, &n, "Measurements:"); RLine(buf, &n);
    PSetC(s, "  Clock: "); PCatNum(s, c.mhz10 / 10); PCatC(s, ".");
    PCatNum(s, c.mhz10 % 10); PCatC(s, " MHz");
    if (AboveStock(&c)) {
        PCatC(s, " (this model's own clock: "); PCatNum(s, c.stock10 / 10); PCatC(s, ".");
        PCatNum(s, c.stock10 % 10); PCatC(s, " MHz)");
    }
    RAddP(buf, &n, s); RLine(buf, &n);
    if (c.onUs > 0) {
        PSetC(s, "  Reads, cache on: "); PCatNum(s, c.onUs); PCatC(s, " us");
        RAddP(buf, &n, s); RLine(buf, &n);
        PSetC(s, "  Reads, cache off: "); PCatNum(s, c.offUs); PCatC(s, " us");
        PCatC(s, " ("); PCatFixed2(s, c.ratio100); PCatC(s, "x)");
    } else {
        PSetC(s, "  Reads: not measured");
    }
    RAddP(buf, &n, s); RLine(buf, &n);
    /* IIsi: everything the on/off test saw, for a tester's report */
    if (c.siTest != kSiNotRun) {
        PSetC(s, "  IIsi cache switch: "); SiText(&c, s);
        RAddP(buf, &n, s); RLine(buf, &n);
        PSetC(s, "  HWPriv results: flush ");
        if (c.siCalls > 0) PCatNum(s, c.siFlush); else PCatC(s, "not called");
        if (c.siCalls > 1) { PCatC(s, ", enable "); PCatNum(s, c.siOn); }
        if (c.siCalls > 2) { PCatC(s, ", disable "); PCatNum(s, c.siOff); }
        if (c.siBack > 0)  { PCatC(s, "; put back: flush "); PCatNum(s, c.siBackFlush); }
        if (c.siBack > 1)  { PCatC(s, ", enable "); PCatNum(s, c.siBackOn); }
        RAddP(buf, &n, s); RLine(buf, &n);
        if (c.siFoundUs) {
            PSetC(s, "  Cache before the test: ");
            PCatC(s, c.siFound < 0 ? "can't tell" : c.siFound ? "ON" : "OFF");
            PCatC(s, " by timing ("); PCatNum(s, c.siFoundUs); PCatC(s, " us)");
            if (c.rbvRead) PCatC(s, (c.rbvBefore & 1) ? ", register said off" : ", register said on");
            RAddP(buf, &n, s); RLine(buf, &n);
        }
    }
    /* register values only if the register really was read */
    PSetC(s, "  RBV port B");
    if (c.rbvRead && c.siTest != kSiNotRun) {
        PCatC(s, ": before "); PCatHex(s, c.rbvBefore, 2);
        if (c.siCalls > 1) { PCatC(s, ", on "); PCatHex(s, c.rbvOn, 2); }
        if (c.siCalls > 2) { PCatC(s, ", off "); PCatHex(s, c.rbvOff, 2);
                             PCatC(s, ", after "); PCatHex(s, c.rbvAfter, 2); }
    } else if (c.rbvRead) {
        PCatC(s, ": on "); PCatHex(s, c.rbvOn, 2);
        PCatC(s, ", off "); PCatHex(s, c.rbvOff, 2);
        if (c.rbvBit >= 0) { PCatC(s, ", cache bit "); PCatNum(s, c.rbvBit); }
        else PCatC(s, ", no bit moved");
    } else {
        PCatC(s, " unavailable");
        if (TimingOnly(&c) && !IIsi(&c)) PCatC(s, " (IIci only)");
        else if (c.userMode)   PCatC(s, " (VM on)");
        else if (c.siTest == kSiNotAsked) PCatC(s, " (click Run Quick Test first)");
        else if (!c.hwSupport) PCatC(s, " (System lacks the cache calls)");
    }
    RAddP(buf, &n, s); RLine(buf, &n);
    {
        const char *ans[3] = { "not probed", "answers", "no answer" };
        if (c.userMode) ans[0] = "not probed (VM on)";
        if (TimingOnly(&c) && !IIsi(&c)) ans[0] = "not probed (IIci only)";
        PSetC(s, "  $52000000 data window: ");  PCatC(s, ans[c.dataSlot]);
        RAddP(buf, &n, s); RLine(buf, &n);
        PSetC(s, "  $52800000 tag window: ");   PCatC(s, ans[c.tagSlot]);
        RAddP(buf, &n, s); RLine(buf, &n);
        PSetC(s, "  $520F0000 DayStar probe: "); PCatC(s, ans[c.slot]);
        RAddP(buf, &n, s); RLine(buf, &n);
        if (c.state != kNotTested && c.state != kNotIIci && (!TimingOnly(&c) || SiTimed(&c))) {
            short icon = CardIcon(&c);
            PSetC(s, "  Likely card: "); PCatC(s, CardIconName(icon));
            if (icon != kIconUnknown && icon != kIconNoCard)
                PCatC(s, " (closest match to the cards tested so far)");
            RAddP(buf, &n, s); RLine(buf, &n);
        }
        if (c.pick) {
            PSetC(s, "  User-selected card: "); PCatC(s, PickName(c.pick));
            PCatC(s, " (chosen from the menu, not measured)");
            RAddP(buf, &n, s); RLine(buf, &n);
        }
    }
    if (c.sweepN) {
        RAddC(buf, &n, "  Capacity sweep (128K reads per block, time vs 1K):"); RLine(buf, &n);
        for (i = 0; i < c.sweepN; i++) {
            long kb = 1L << i;
            PSetC(s, kb < 10 ? "     " : kb < 100 ? "    " : "   ");
            PCatNum(s, kb); PCatC(s, "K  ");
            PCatNum(s, (long)c.sweepUs[i]); PCatC(s, " us  ");
            if (c.sweepUs[0]) PCatFixed2(s, (long)((c.sweepUs[i] * 100UL + c.sweepUs[0] / 2) / c.sweepUs[0]));
            PCatC(s, "x");
            if (c.sizeKB > 0 && kb == c.sizeKB) PCatC(s, "  <- cache size");
            RAddP(buf, &n, s); RLine(buf, &n);
        }
        if (c.sweepOffUs) {
            PSetC(s, "   Off  ");
            PCatNum(s, (long)c.sweepOffUs); PCatC(s, " us  ");
            if (c.sweepUs[0]) PCatFixed2(s, (long)((c.sweepOffUs * 100UL + c.sweepUs[0] / 2) / c.sweepUs[0]));
            PCatC(s, "x  (cache off, 64K block)");
            RAddP(buf, &n, s); RLine(buf, &n);
        }
        if (c.sizeKB == kStepUnclear) {
            RAddC(buf, &n, "  No clean step: some blocks read slower, but not all the bigger ones 30% slower"); RLine(buf, &n);
        } else if (c.sizeKB < 0) {
            PSetC(s, "  No step found up to "); PCatNum(s, c.sweepMaxKB); PCatC(s, " KB");
            RAddP(buf, &n, s); RLine(buf, &n);
        }
    } else if (c.state != kNotTested) {
        RAddC(buf, &n, "  Capacity sweep: not run (no memory)"); RLine(buf, &n);
    }
    if (c.dStride) {
        PSetC(s, "  Data SRAM: mask "); PCatHex(s, c.dMask, 8);
        PCatC(s, ", stride "); PCatNum(s, c.dStride);
        PCatC(s, ", span "); PCatNum(s, c.dSpan);
        RAddP(buf, &n, s); RLine(buf, &n);
    }
    if (c.tStride) {
        PSetC(s, "  Tag SRAM: mask "); PCatHex(s, c.tMask, 8);
        PCatC(s, ", stride "); PCatNum(s, c.tStride);
        PCatC(s, ", span "); PCatNum(s, c.tSpan);
        RAddP(buf, &n, s); RLine(buf, &n);
    }
    if (c.passesDone > 1 || c.extStopped) {
        PSetC(s, "  Chip test passes: "); PCatNum(s, c.passesDone);
        if (c.extStopped) PCatC(s, " (stopped)");
        RAddP(buf, &n, s); RLine(buf, &n);
    }
    if (c.card == kCardDataFail || c.card == kCardTagFail) {
        static const char *names[4] = { "pattern", "Mod-3 up", "Mod-3 down", "March" };
        PSetC(s, "  Failure: ");
        PCatC(s, c.card == kCardDataFail ? "data, " : "tag, ");
        PCatC(s, names[c.failTest & 3]);
        if (c.failPass > 1) { PCatC(s, ", pass "); PCatNum(s, c.failPass); }
        RAddP(buf, &n, s); RLine(buf, &n);
        PSetC(s, "    at +"); PCatHex(s, c.failOff, 5);
        PCatC(s, ": read "); PCatHex(s, c.failGot, 8);
        PCatC(s, ", wrote "); PCatHex(s, c.failWant, 8);
        RAddP(buf, &n, s); RLine(buf, &n);
    }

    ZeroScrap();
    PutScrap(n, 'TEXT', buf);
    DisposePtr(buf);

    PSetC(s, "Report copied");
    PSetC(txt[0], "Every row and the raw measurements are on the clipboard. Paste them into a text file or a forum post.");
    PSetC(txt[1], c.card == kCardNotRun && ChipTestWorthTrying(&c)
                  ? (c.userMode ? "Tip: turn Virtual Memory off to include the probes and the chip test."
                                : "Tip: to include the chip test, click Advanced, then Run All Tests.") : "");
    ShowInfo(s, txt[0], txt[1], kNoColour);
}

/* ------------------------------------------------------------------ */
/* entry point                                                          */

/* The panel's first instructions. Everything else here is 68020/68030 code, so a
   68000 Mac (Plus, SE, Portable, PowerBook 100...) must never reach it: up to
   1.2b2 that crashed the Finder. This part is plain 68000 code with no
   relocation. CPUFlag ($012F, set by the ROM): 0 = 68000, 1 = 68010, 2 = 68020...
   There, initDev shows alert -4064 and returns cdevGenErr, so the Control Panel
   goes no further. Stack on entry: return address, cpDialog 4, cdevValue 8,
   theEvent 12, cPanelID 16, numItems 18, item 20, message 22, result 24. */
asm(
"    .text\n"
"    .even\n"
"    .globl CACHECDEVGATE\n"
"CACHECDEVGATE:\n"
"    cmpi.b  #2,0x012F.w\n"
"    bcs.s   1f\n"
"    bra.l   CACHECDEVMAIN\n"                /* 68020 or better */
"1:  move.l  8(%sp),24(%sp)\n"               /* result = cdevValue */
"    tst.w   22(%sp)\n"                      /* initDev? */
"    bne.s   2f\n"
"    moveq   #-1,%d0\n"                      /* result = cdevGenErr */
"    move.l  %d0,24(%sp)\n"
"    subq.w  #2,%sp\n"                       /* StopAlert(-4064, nil) */
"    move.w  #-4064,-(%sp)\n"
"    clr.l   -(%sp)\n"
"    .short  0xA986\n"
"    addq.w  #2,%sp\n"
"2:  move.l  (%sp)+,%a0\n"
"    lea     20(%sp),%sp\n"                  /* pascal: the callee drops the arguments */
"    jmp     (%a0)\n"
);

pascal long CacheCdevMain(short message, short item, short numItems,
                          short cPanelID, EventRecord *theEvent,
                          long cdevValue, DialogPtr cpDialog)
{
    CacheStateH h;

    RETRO68_RELOCATE();
    (void)cPanelID; (void)theEvent;

    if (message == macDev)
        return 1;

    if (message == initDev) {
        h = (CacheStateH)NewHandleClear(sizeof(CacheState));
        if (!h) return cdevMemErr;
        (*h)->state = kNotTested;
        if (kStartAdvanced) (*h)->cardPending = 1;   /* test builds */
        else (*h)->pending = 1;         /* simple view: Quick Check on opening */
        (*h)->rbvBit = -1;
        (*h)->extWasOn = -1;
        (*h)->hwSupport = 1;
#ifdef FORCE_DEPTH              /* emulator test builds: screen depth, 1 = colour */
        SetDepth(GetMainDevice(), FORCE_DEPTH, 1, FORCE_COLOUR);
#endif
        SetView(cpDialog, numItems, h, kStartAdvanced);   /* simple view first */
        ShowResults(cpDialog, numItems, h);
        return (long)h;
    }

    h = (CacheStateH)cdevValue;
    if (!h || cdevValue == cdevGenErr) return cdevValue;

    switch (message) {
        case hitDev:
            if (item - numItems == kItemHelp) {          /* "?": About box */
                ShowAbout();
            } else if (item - numItems == kItemIcon) {   /* picture: name the card */
                CardMenu(cpDialog, numItems, h);
                ShowResults(cpDialog, numItems, h);      /* new name and picture */
            } else if (RowOfItem(item - numItems, &(short){0}) >= 0) {
                ShowRowHelp(h, item - numItems);         /* a row: explain it */
            } else if (item - numItems == kItemLight || item - numItems == kItemLight2) {
                ShowLightHelp(h, cpDialog, numItems, item - numItems);   /* summary */
            } else if (item - numItems == kItemView) {   /* Advanced / Simple */
                /* shows more or less; runs nothing (up to 1.1.3 Advanced also
                   started the chip test, which writes to the card) */
                SetView(cpDialog, numItems, h, !(*h)->advanced);
                UpdateRunTitle(cpDialog, numItems, h, theEvent);
                ShowResults(cpDialog, numItems, h);
            } else if (item - numItems == kItemScroll) { /* scroll bar */
                ScrollClick(cpDialog, numItems, h, theEvent);
            } else if (item - numItems == kItemReport) { /* Copy Report */
                CopyReport(h, cpDialog, numItems);
            } else if (item - numItems == kItemTest && (*h)->extEnd &&
                       TickCount() - (*h)->extEnd < 120) {
                /* Within 2 seconds of the end of an extended test: an extra click meant
                   to stop it, not to start it again. */
            } else if (item - numItems == kItemTest) {   /* Run ... Test(s) */
                (*h)->state = kNotTested;
                (*h)->card = kCardNotRun;        /* old chip results don't outlive a new run */
                (*h)->siAsked = 1;               /* IIsi: the cache may be switched now */
                if ((*h)->advanced && (*h)->optShown) {     /* both tests, as the button says */
                    /* Option-click: the chip tests 128 times (MacTest Pro's count) */
                    (*h)->extended = ((theEvent && (theEvent->modifiers & optionKey)) || OptionDown()) ? 1 : 0;
                    (*h)->cardPending = 1;
                } else {                         /* Quick Check only */
                    (*h)->pending = 1;
                }
                ShowResults(cpDialog, numItems, h);
            }
            break;

        case nulDev:
            UpdateRunTitle(cpDialog, numItems, h, theEvent);
            if ((*h)->pending) {
                (*h)->pending = 0;
                RunTest(h, cpDialog, numItems);
                ShowResults(cpDialog, numItems, h);
#ifdef ABOUT_ON_OPEN            /* emulator test builds only */
                ShowAbout();
#endif
#ifdef AUTO_CARD_TEST           /* emulator test builds only */
                (*h)->cardPending = 1;
#endif
            } else if ((*h)->cardPending) {
                RunTest(h, cpDialog, numItems);
                if (ChipTestWorthTrying(*h))
                    RunCardTest(h, cpDialog, numItems);
                (*h)->extended = 0;
                (*h)->cardPending = 0;
                ShowResults(cpDialog, numItems, h);
#ifdef REPORT_ON_OPEN           /* emulator test builds: copy the report */
                CopyReport(h, cpDialog, numItems);
#endif
#ifdef LIGHTHELP_ON_OPEN         /* emulator test builds: show a light's summary */
                ShowLightHelp(h, cpDialog, numItems, LIGHTHELP_ON_OPEN);
#endif
#ifdef ROWHELP_ON_OPEN           /* emulator test builds: show one row's details */
                ShowRowHelp(h, ROWHELP_ON_OPEN);
#endif
#ifdef FAKE_FLUSH_FAIL          /* emulator test builds: then press Run Test once */
                { static short again = 1; if (again) { again = 0; (*h)->state = kNotTested; (*h)->pending = 1; } }
#endif
            }
            break;

        case deactivDev:
            if ((*h)->bar) HiliteControl((*h)->bar, 255);
            break;

        case updateDev:
        case activDev:
            if (message == activDev && (*h)->bar) HiliteControl((*h)->bar, 0);
            DrawLights(cpDialog, numItems, h);
            break;

        case closeDev:
            /* If the window was moved, the Finder now saves its place and size in our
               file. The Advanced window is taller than an SE/30's screen, and with
               that saved the Finder can't open the panel again (error -192). So it
               always closes at the simple size (new in 1.2b7). */
            if ((*h)->advanced) SetView(cpDialog, numItems, h, 0);
            DisposeHandle((Handle)h);
            return 0;
    }
    return cdevValue;
}
