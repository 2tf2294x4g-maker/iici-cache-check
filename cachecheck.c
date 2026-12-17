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
 * On request ("Full Test" = the automatic tests plus this):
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
    kItemTest    = 1,       /* "Run Test" button (always visible) */
    kItemView    = 2,       /* "Advanced" / "Simple" button */
    kItemTitle   = 3,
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
    kItemFNote   = 35,
    kItemIcon    = 36,      /* the panel's own icon, top right */
    kItemHelp    = 37,      /* "?" circle under it: About box */
    kItemQRow6   = 38,      /* 6th Quick Check row (added in 1.0.1) */
    kItemQDot6   = 39,
    kItemReport  = 40       /* "Copy Report" button (added in 1.1.2) */
};
#define kSRows 5
#define kSimpleBottom 168           /* window bottom, simple view (= 'nrct') */
#define kAdvBottom    394           /* window bottom, advanced view */
#ifndef kStartAdvanced              /* emulator test builds can open in Advanced */
#define kStartAdvanced 0
#endif
#define kQRows 6
#define kFRows 2

/* ---- overall verdicts ---- */
enum {
    kNotTested = 0, kWorking, kNotDetected, kInconclusive, kDataError,
    kNotIIci, kNoMemory, kCardMissing, kCardBad, kCardNoSpeed, kAccelerator,
    kSlotNoRAM,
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

/* CPU clock check: a stock IIci is 25 MHz. A faster CPU means an
   accelerator in the cache slot (e.g. DayStar PowerCache), whose cache is
   not an Apple-style card, so the cache tests don't apply. */
#define kClockShort      1250L      /* loop passes: 2 ms at 25 MHz */
#define kClockLong       6250L      /* 10 ms */
#define kClockRuns       12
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

/* HWPriv selectors (IIci Developer Notes, table 4-2) */
#define kEnableExtCache  4
#define kDisableExtCache 5
#define kFlushExtCache   6

typedef struct {
    short state, pending, cardPending;
    short advanced;         /* 0 = simple view, 1 = details */
    long  machType;
    unsigned char machName[64];   /* from the System's model-name list */
    long  mhz10;            /* measured CPU clock x10 */
    short accel;            /* faster than a stock IIci */
    short is030;            /* Gestalt 'proc' says 68030 */
    short slot;             /* kSlot* : read-only probe of $520F0000 */
    short dataSlot;         /* kSlot* : read-only probe of $52000000, Apple's
                               data window (shown only; no verdict uses it yet) */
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

    /* speed + main RAM */
    long  ratio100, onUs, offUs;
    short mainOK;

    /* cache size by timing (zigzagjoe's suggestion, 68kMLA 2026-11-29,
       after David Cook's cache-size utility and tests) */
    short sizeKB;           /* 0 = not measured, -1 = no step found, else KB */
    short sweepMaxKB;       /* largest block timed */
    short sweepN;           /* blocks timed: 1K, 2K, ... (for the report) */
    unsigned long sweepUs[9];   /* best time per block, microseconds */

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
    short extended;         /* Option-click Run Test: repeat the chip tests */
    short passesDone;       /* chip-test passes completed (1 normally) */
    short failPass;         /* pass that failed (0 = none) */
    short extStopped;       /* extended run stopped by a click */
    short optShown;         /* Run Test currently reads "Test x128" */
} CacheState, **CacheStateH;

static void MacLine(CacheState *c, Str255 s, short width);
static void SetItemText(DialogPtr d, short numItems, short item, Str255 s);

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

static short ExtCacheResult(short selector)
{
    register long d0 asm("d0") = selector;
    register long a0 asm("a0") = 0;
    if (selector == 4 /* EnableExtCache */ && CacheLocked()) return -1;
    asm volatile(".short 0xA198" : "+d"(d0), "+a"(a0) : : "d1", "d2", "a1", "cc", "memory");
    return (short)d0;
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
   instruction cache, no data accesses). Returns elapsed microseconds. */
static unsigned long ClockLoop(long n)
{
    unsigned long t0 = MicrosLo(), t1;
    asm volatile(
        "1:\n\t"
        "add.l %%d1,%%d2\n\tadd.l %%d1,%%d2\n\tadd.l %%d1,%%d2\n\tadd.l %%d1,%%d2\n\t"
        "add.l %%d1,%%d2\n\tadd.l %%d1,%%d2\n\tadd.l %%d1,%%d2\n\tadd.l %%d1,%%d2\n\t"
        "add.l %%d1,%%d2\n\tadd.l %%d1,%%d2\n\tadd.l %%d1,%%d2\n\tadd.l %%d1,%%d2\n\t"
        "add.l %%d1,%%d2\n\tadd.l %%d1,%%d2\n\tadd.l %%d1,%%d2\n\tadd.l %%d1,%%d2\n\t"
        "subq.l #1,%0\n\t"
        "bne.s 1b"
        : "+d"(n) : : "d1", "d2", "cc");
    t1 = MicrosLo();
    return t1 - t0;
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
   difference is used, which cancels _Microseconds' own call time. Runs are
   short (2-10 ms at 25 MHz) so most fit between interrupts; a single 32 ms
   run, as in 1.1, always caught a few and read a 25 MHz IIci as 24. */
static long MeasureMHz10(void)
{
    unsigned long t1, t2;
    ClockLoop(kClockShort);                     /* load the i-cache */
    t1 = BestClock(kClockShort);
    t2 = BestClock(kClockLong);
    if (t2 <= t1) return 0;
    return (long)((kCyclesPerIter * (kClockLong - kClockShort) * 10UL + (t2 - t1) / 2)
                  / (t2 - t1));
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
#define kSweepMaxKB   256
#define kSweepMinKB   64          /* smallest buffer worth sweeping */
#define kStepPct      130         /* >= 30% slower per read = past the cache */

static void SizeSweep(CacheStateH h)
{
    Ptr p = 0;
    Handle th = 0;
    OSErr err;
    long maxKB, kb;
    unsigned long base = 0, t, best;
    short r, found = 0;

    (*h)->sizeKB = 0;
    (*h)->sweepMaxKB = 0;
    (*h)->sweepN = 0;
    for (maxKB = kSweepMaxKB; maxKB >= kSweepMinKB; maxKB >>= 1) {
        p = NewPtr(maxKB * 1024L);
        if (p) break;
        th = TempNewHandle(maxKB * 1024L, &err);    /* System 7 temporary memory */
        if (th && err == noErr) { HLock(th); p = *th; break; }
        th = 0;
    }
    if (!p) return;

    for (kb = 1; kb <= maxKB; kb <<= 1) {
        long bytes = kb * 1024L;
        TimeReads((volatile long *)p, bytes, bytes / kStride);     /* load the block */
        best = 0xFFFFFFFFUL;
        for (r = 0; r < 2; r++) {
            t = TimeReads((volatile long *)p, bytes, kSweepReads);
            if (t < best) best = t;
        }
        if ((*h)->sweepN < 9) (*h)->sweepUs[(*h)->sweepN++] = best;
        if (kb == 1) {
            base = best;
        } else if (!found && best * 100UL > base * (unsigned long)kStepPct) {
            (*h)->sizeKB = (short)(kb / 2);          /* the last block that fit */
            found = 1;          /* keep timing the rest, for the report */
        }
    }
    (*h)->sweepMaxKB = (short)maxKB;
    if (!found) (*h)->sizeKB = -1;
    if (th) DisposeHandle(th); else DisposePtr(p);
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

/* Pattern test; returns false and fills failOff/got/want on a mismatch. */
static Boolean PatternTest(volatile unsigned long *base, long stride, long span,
                           unsigned long mask, CardTest *t)
{
    static const unsigned long pats[4] = {
        0x00000000UL, 0xFFFFFFFFUL, 0xAAAAAAAAUL, 0x55555555UL };
    long n = span / stride, i;
    short p;

    for (p = 0; p < 6; p++) {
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
   three phases are written and checked, bottom-up or top-down. */
static Boolean Mod3Test(volatile unsigned long *base, long stride, long span,
                        unsigned long mask, CardTest *t, Boolean down)
{
    static const unsigned long pat[3] = {
        0x6DB6DB6DUL, 0xB6DB6DB6UL, 0xDB6DB6DBUL };
    long n = span / stride, k;
    short ph;

    /* r = (i + ph) % 3, kept by counting (no divide per cell: this runs
       with interrupts off) */
    for (ph = 0; ph < 3; ph++) {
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
    return PatternTest(base, stride, span, mask, t) &&
           Mod3Test(base, stride, span, mask, t, false) &&
           Mod3Test(base, stride, span, mask, t, true) &&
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

/* Extended test (Option-click Run Test): repeat every chip test on the
   layout the first pass learned, like MacTest Pro's 128 passes. */
#define kExtPasses 128
static long CardRepeatFn(void *p)
{
    CardTest *t = (CardTest *)p;
    if (!ChipTests(kCardData, t->dStride, t->dSpan, t->dMask, t)) {
        t->result = kCardDataFail; return 0;
    }
    if (!ChipTests(kCardTag, t->tStride, t->tSpan, t->tMask, t)) {
        t->result = kCardTagFail; return 0;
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
       RBV bit (when we found one) reads as "disabled" - or nothing is written. */
    (*h)->offResult = ExtCacheResult(kDisableExtCache);
    if ((*h)->offResult != 0 || !CacheReadsOff(h)) {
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

    /* Extended: more passes. Each pass runs with interrupts off (well under
       a second); between passes they come back on, so the clock and mouse
       keep going. The caches stay off throughout. A click stops it. */
    if ((*h)->extended && (t.result == kCardPass || t.result == kCardPassTagUnknown)) {
        short keep = t.result, pass;
        for (pass = 2; pass <= kExtPasses; pass++) {
            Str255 m;
            PSetC(m, "Extended test: pass ");
            PCatNum(m, pass);
            PCatC(m, " of 128 - click to stop");
            SetItemText(d, numItems, kItemStatus2, m);
            if (Button()) {
                (*h)->extStopped = 1;
                while (Button()) ;
                FlushEvents(mDownMask | mUpMask, 0);
                break;
            }
            if (Run52(CardRepeatFn, &t) < 0) t.result = kCardBusError;
            if (t.result != keep) { (*h)->failPass = pass; break; }
            (*h)->passesDone = pass;
        }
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

/* Verdict of the Quick Check section (never uses the card RAM test). */
static void Verdict(CacheStateH h)
{
    CacheState *c = *h;
    if (c->machType != gestaltMacIIciType) { c->state = kNotIIci; return; }
    if (c->state == kNoMemory || c->state == kLockedOff) return;
    if (!c->is030) { c->state = kAccelerator; return; }
    if (!c->mainOK) { c->state = kDataError; return; }
    if (c->accel) { c->state = kAccelerator; return; }
    /* The speed-up is measured; the probe only says whether $520F0000
       answered (a card need not decode it), so speed decides first. */
    if (c->ratio100 >= kWorkingRatio)      c->state = kWorking;
    else if (c->ratio100 >= kAbsentRatio)  c->state = kInconclusive;
    else if (c->slot == kSlotEmpty)        c->state = kCardMissing;
    else if (c->slot == kSlotResponds)     c->state = kCardNoSpeed;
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
    if (c->cacheLeftOff) return kFullLeftOff;
    if (c->state != kNotTested && c->machType == gestaltMacIIciType &&
        (c->accel || !c->is030))       return kFullUnavailable;
    if (c->state != kNotTested && c->slot == kSlotEmpty && c->card == kCardNotRun &&
        c->ratio100 < kWorkingRatio)
                                       return kFullEmptySlot;
    switch (c->card) {
        case kCardSkippedVM:  return kFullVM;
        case kCardBusError:
        case kCardFloat:
            /* Apple's test window is optional for card makers: if the cache
               clearly works, the card just doesn't offer chip-test access. */
            if (c->ratio100 >= kWorkingRatio) return kFullNoAccess;
            return (c->card == kCardFloat && c->slot == kSlotResponds)
                   ? kFullNoRAM : kFullNoCard;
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
   that is used only for IDs missing here. */
static const struct { unsigned char id; const char *name; } kModels[] = {
    {1, "Macintosh 128K/512K"}, {2, "Macintosh XL"}, {3, "Macintosh 512Ke"},
    {4, "Macintosh Plus"}, {5, "Macintosh SE"}, {6, "Macintosh II"},
    {7, "Macintosh IIx"}, {8, "Macintosh IIcx"}, {9, "Macintosh SE/30"},
    {10, "Macintosh Portable"}, {11, "Macintosh IIci"}, {13, "Macintosh IIfx"},
    {17, "Macintosh Classic"}, {18, "Macintosh IIsi"}, {19, "Macintosh LC"},
    {20, "Macintosh Quadra 900"}, {21, "PowerBook 170"},
    {22, "Macintosh Quadra 700"}, {23, "Macintosh Classic II"},
    {24, "PowerBook 100"}, {25, "PowerBook 140"}, {26, "Macintosh Quadra 950"},
    {27, "Macintosh LC III"}, {29, "PowerBook Duo 210"},
    {30, "Macintosh Centris 650"}, {32, "PowerBook Duo 230"},
    {33, "PowerBook 180"}, {34, "PowerBook 160"}, {35, "Macintosh Quadra 800"},
    {36, "Macintosh Quadra 650"}, {37, "Macintosh LC II"},
    {38, "PowerBook Duo 250"}, {44, "Macintosh IIvi"}, {48, "Macintosh IIvx"},
    {49, "Macintosh Color Classic"}, {52, "Macintosh Centris 610"},
    {53, "Macintosh Quadra 610"}, {60, "Macintosh Centris 660AV"},
    {0, 0}
};

#define kMachineNameStrID (-16395)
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

static void RunTest(CacheStateH h)
{
    long mach = 0;
    Ptr buf;
    CursHandle watch;
    unsigned long on, off;

    if (Gestalt(gestaltMachineType, &mach) != noErr) mach = 0;
#ifdef kFakeMach                /* emulator test builds: pretend to be another Mac */
    mach = kFakeMach;
#endif
    (*h)->machType = mach;
    {
        unsigned char name[64];
        MachineName(mach, name);
        BlockMove(name, (*h)->machName, name[0] + 1);
    }
    (*h)->ratio100 = 0;
    (*h)->onUs = (*h)->offUs = 0;
    (*h)->mainOK = 1;
    (*h)->sizeKB = 0;
    (*h)->state = kNotTested;

    if (mach != gestaltMacIIciType) { Verdict(h); return; }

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
    SizeSweep(h);                    /* cache still on */
    (*h)->mainOK = MainRAMTest((volatile long *)buf, kSmallBytes);
    ExtCache(kDisableExtCache);
    off = BestOf((volatile long *)buf);
    /* Read-only probe of Apple's data window, with the external cache off
       as in the Full Test, whose first access is this same read. */
    if (!(*h)->userMode) {
        (*h)->dataSlot = Run52(DataProbeFn, 0) < 0 ? kSlotEmpty : kSlotResponds;
        (*h)->tagSlot  = Run52(TagProbeFn, 0)  < 0 ? kSlotEmpty : kSlotResponds;
    }
    if ((*h)->extWasOn != 0) { ExtCache(kFlushExtCache); ExtCache(kEnableExtCache); }

    (*h)->onUs = (long)on;
    (*h)->offUs = (long)off;
    (*h)->ratio100 = on ? (long)((off * 100UL + on / 2) / on) : 0;

    DisposePtr(buf);
    InitCursor();
    Verdict(h);
}

/* ------------------------------------------------------------------ */
/* display                                                              */

static void SetItemText(DialogPtr d, short numItems, short item, Str255 s)
{
    short type; Handle ih; Rect r;
    GetDialogItem(d, numItems + item, &type, &ih, &r);
    if (ih) SetDialogItemText(ih, s);
}

static void PaintLight(DialogPtr d, short numItems, short item, long fill)
{
    short type; Handle ih; Rect r;
    GetDialogItem(d, numItems + item, &type, &ih, &r);
    ForeColor(fill);
    PaintOval(&r);
    ForeColor(blackColor);
    FrameOval(&r);
}

/* Each section has a big light plus one dot per row:
   green = good, red = problem, yellow = unclear,
   blue = accelerator, white = not tested / not applicable. */
typedef struct {
    long  qLight, fLight;
    long  qDot[kQRows], fDot[kFRows];
} Colors;

/* Rows are "Label\tValue": the label is drawn at the left, the value
   right-aligned (DrawRow). A row with no tab is one plain line. */
static void QuickRows(CacheState *c, Str255 txt[kQRows], long dot[kQRows])
{
    Boolean tested = c->state != kNotTested;
    Boolean ci = c->machType == gestaltMacIIciType;
    Boolean helps = c->ratio100 >= kWorkingRatio;
    short i;

    for (i = 0; i < kQRows; i++) { txt[i][0] = 0; dot[i] = whiteColor; }
    if (!tested) { PSetC(txt[0], "Probes, switch, speed, capacity, data"); return; }
    if (!ci) { MacLine(c, txt[0], 180); return; }

    if (c->state == kLockedOff) {
        PSetC(txt[0], "A chip test's flush failed: this panel");
        PSetC(txt[1], "keeps the cache OFF, but other software");
        PSetC(txt[2], "could turn it on. Restart now.");
        dot[1] = redColor;
        return;
    }

    /* 0: Apple's documented data and tag SRAM windows, read only */
    PSetC(txt[0], "Apple test interface\t");
    if (c->dataSlot == kSlotResponds && c->tagSlot == kSlotResponds) {
        PCatC(txt[0], "Data + tag");      /* MacTest Pro's "card is there" */
        dot[0] = greenColor;
    } else if (c->dataSlot == kSlotResponds || c->tagSlot == kSlotResponds) {
        /* one window only: not an Apple-style card */
        PCatC(txt[0], c->dataSlot == kSlotResponds ? "Data only" : "Tag only");
        dot[0] = helps ? whiteColor : yellowColor;
    } else if (c->dataSlot == kSlotEmpty) {
        /* third-party cards needn't decode it: only red with no speed-up */
        PCatC(txt[0], "No response");
        dot[0] = helps ? whiteColor : redColor;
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
        dot[1] = (helps || c->dataSlot == kSlotResponds || c->tagSlot == kSlotResponds)
                 ? whiteColor : redColor;
    } else {
        PCatC(txt[1], c->userMode ? "Skipped (VM on)" : "Not checked");
    }

    /* 2: is the Mac's cache switch on? */
    PSetC(txt[2], "Cache enabled\t");
    if (!c->is030) {
        PCatC(txt[2], "Not checked");
    } else if (!c->hwSupport) {
        PCatC(txt[2], "No System support");
        dot[2] = redColor;
    } else if (c->rbvBit >= 0 || c->rbvBit == -2) {
        PCatC(txt[2], c->extWasOn ? "Yes" : "NO");
        PCatC(txt[2], " (RBV bit ");
        PCatNum(txt[2], c->rbvBit >= 0 ? c->rbvBit : 0);
        PCatC(txt[2], ")");
        dot[2] = c->extWasOn ? greenColor : redColor;
    } else {
        PCatC(txt[2], c->userMode ? "Not read (VM on)" : "Can't tell");
        dot[2] = yellowColor;
    }

    /* 3: does the cache make memory faster? */
    PSetC(txt[3], "Speed-up from cache\t");
    if (!c->is030 || c->state == kNoMemory) {
        PCatC(txt[3], "Not checked");
    } else {
        PCatFixed2(txt[3], c->ratio100);
        PCatC(txt[3], "x");
        if (helps)                             dot[3] = greenColor;
        else if (c->ratio100 >= kAbsentRatio) { PCatC(txt[3], " (small)"); dot[3] = yellowColor; }
        else if (c->accel)                     PCatC(txt[3], " (accelerator cache off?)");
        else                                 { PCatC(txt[3], " (none)"); dot[3] = redColor; }
    }

    /* 4: cache size, from where the read time steps up */
    PSetC(txt[4], "Cache capacity\t");
    if (c->sizeKB > 0) {
        PCatNum(txt[4], c->sizeKB);
        PCatC(txt[4], " KB");
        dot[4] = greenColor;
    } else if (c->sizeKB < 0 && helps) {
        PCatC(txt[4], "Over ");
        PCatNum(txt[4], c->sweepMaxKB);
        PCatC(txt[4], " KB?");
        dot[4] = yellowColor;
    } else if (c->sizeKB < 0) {
        PCatC(txt[4], "No cache seen");
    } else {
        PCatC(txt[4], "Not measured");
    }

    /* 5: does data come back correctly through the cache? */
    PSetC(txt[5], "Functional verification\t");
    if (!c->is030 || c->state == kNoMemory) {
        PCatC(txt[5], "Not checked");
    } else if (c->mainOK && helps) {
        PCatC(txt[5], "Passed");
        dot[5] = greenColor;
    } else if (c->mainOK) {
        /* no working cache: the reads came straight from RAM, so this
           checked nothing about a cache */
        PCatC(txt[5], "Passed (no cache in use)");
    } else {
        PCatC(txt[5], "WRONG DATA");
        dot[5] = redColor;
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
            PSetC(txt[0], "Turn VM off: Memory control panel,");
            PSetC(txt[1], "Virtual Memory Off, restart, Run Test");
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
            if (c->offRBV >= 0) {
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
                PSetC(txt[0], "Data SRAM\tPassed?, ");     /* not Apple's layout */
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
                PSetC(txt[1], "Tag SRAM\tPassed?, ");
                DescribeRAM(txt[1], c->tStride, c->tSpan, c->tMask);
                dot[1] = yellowColor;
            }
            break;
        default:
            PSetC(txt[0], "Data SRAM (cached data)\tNot tested");
            PSetC(txt[1], "Tag SRAM (cache addresses)\tNot tested");
            break;
    }
}

static long QuickColor(CacheState *c)
{
    switch (c->state) {
        case kWorking:      return greenColor;
        case kNotDetected:
        case kDataError:
        case kLockedOff:
        case kCardMissing:  return redColor;
        case kInconclusive:
        case kCardNoSpeed:  return yellowColor;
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
    y = r.top + 12;
    for (k = 1; k <= s[0] && s[k] != '\t'; k++) ;
    if (k > s[0]) {
        BlockMove(s, lab, s[0] + 1);
        TruncString(r.right - r.left, lab, 0 /* truncEnd */);
        MoveTo(r.left, y);
        DrawString(lab);
        return;
    }
    lab[0] = k - 1;
    BlockMove(s + 1, lab + 1, lab[0]);
    val[0] = s[0] - k;
    BlockMove(s + k + 1, val + 1, val[0]);
    TruncString((r.right - r.left) * 2 / 3, val, 0 /* truncEnd */);
    w = StringWidth(val);
    MoveTo(r.right - w, y);
    DrawString(val);
    TruncString(r.right - w - 10 - r.left, lab, 0 /* truncEnd */);
    MoveTo(r.left, y);
    DrawString(lab);
}

static short QRowItem(short i) { return i < 5 ? kItemQRow + i : kItemQRow6; }
static short QDotItem(short i) { return i < 5 ? kItemQDot + i : kItemQDot6; }

/* A row with no text gets no dot. */
static void DotOrBlank(DialogPtr d, short numItems, short item, long fill, unsigned char len)
{
    if (len) {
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
        case kNotDetected:  PSetC(s, "No speed-up: no card, or switched off"); break;
        case kInconclusive: PSetC(s, "Small speed-up: click Run Test"); break;
        case kDataError:    PSetC(s, "Cache returns BAD DATA"); break;
        case kNotIIci:      PSetC(s, "This Mac is not a IIci"); break;
        case kNoMemory:     PSetC(s, "Not enough memory to test"); break;
        case kLockedOff:    PSetC(s, "Flush failed - restart now"); break;
        case kCardMissing:  PSetC(s, "No working cache: no response, no speed-up"); break;
        case kCardNoSpeed:  PSetC(s, "Probe answered, but no speed-up"); break;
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
    if (c->ratio100 >= kAbsentRatio)  return yellowColor;
    return redColor;
}

/* "Performance improvement\t1.45x" */
static void SpeedText(CacheState *c, Str255 s)
{
    s[0] = 0;
    if (c->machType != gestaltMacIIciType) return;
    PSetC(s, "Performance improvement\t");
    if (!SpeedMeasured(c)) { PCatC(s, "Not measured"); return; }
    PCatFixed2(s, c->ratio100);
    PCatC(s, "x");
    if (c->ratio100 < kWorkingRatio && c->ratio100 >= kAbsentRatio) PCatC(s, " (small)");
    else if (c->ratio100 < kAbsentRatio) PCatC(s, " (none)");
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
        PSetC(txt[4], "Performance improvement\tNot measured");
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
    } else if (c->dataSlot == kSlotResponds || c->tagSlot == kSlotResponds ||
               c->slot == kSlotResponds) {
        PCatC(txt[2], "Answers, no speed-up");
        dot[2] = yellowColor;
    } else if (c->ratio100 >= kAbsentRatio) {
        PCatC(txt[2], "Unclear: Run Test");
        dot[2] = yellowColor;
    } else {
        PCatC(txt[2], "NOT FOUND");
        dot[2] = redColor;
    }

    /* 3: is the cache switched on? */
    PSetC(txt[3], "Cache enabled\t");
    if (!c->is030) {
        PCatC(txt[3], "Not checked");
    } else if (!c->hwSupport) {
        PCatC(txt[3], "No System support");
        dot[3] = redColor;
    } else if (c->rbvBit == -1) {
        PCatC(txt[3], c->userMode ? "Not read (VM on)" : "Can't tell");
        dot[3] = yellowColor;
    } else if (c->extWasOn) {
        PCatC(txt[3], "Yes");
        dot[3] = greenColor;
    } else {
        PCatC(txt[3], "NO");
        dot[3] = redColor;
    }

    /* 4: speed */
    SpeedText(c, txt[4]);
    if (SpeedMeasured(c)) {
        dot[4] = SpeedColor(c);
        /* An accelerator's own cache needn't follow the Mac's cache switch
           (the P31 didn't, with Power Central off): no speed-up is no fault. */
        if (accel && c->ratio100 < kAbsentRatio) {
            PSetC(txt[4], "Performance improvement\t");
            PCatFixed2(txt[4], c->ratio100);
            PCatC(txt[4], "x (accelerator cache off?)");
            dot[4] = whiteColor;
        }
    }
}

/* Simple view = the window down to kSimpleBottom; Advanced grows it
   downward to show the Quick Check rows and the Full Test. */
static void SetView(DialogPtr d, short numItems, CacheStateH h, short adv)
{
    short type; Handle ih; Rect r;
    GrafPtr savePort;

    (*h)->advanced = adv;
    GetDialogItem(d, numItems + kItemView, &type, &ih, &r);
    if (ih) SetControlTitle((ControlHandle)ih,
                            (ConstStringPtr)(adv ? "\pSimple" : "\pAdvanced"));

    GetPort(&savePort);
    SetPort(d);
    r = d->portRect;
    SizeWindow(d, r.right - r.left,
               (adv ? kAdvBottom : kSimpleBottom) - r.top, true);
    SetPort(savePort);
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

    {   /* the same cache-card icon as in the Finder and at startup */
        short type; Handle ih; Rect r;
        GetDialogItem(d, numItems + kItemIcon, &type, &ih, &r);
        PlotIconID(&r, atNone, ttNone, -4064);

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
    SimpleRows(&c, st, sd);
    PaintLight(d, numItems, kItemLight, QuickColor(&c));
    for (i = 0; i < kSRows; i++) {
        DotOrBlank(d, numItems, kItemSDot + i, sd[i], st[i][0]);
        DrawRow(d, numItems, kItemSRow + i, st[i]);
    }

    if (c.advanced) {
        QuickRows(&c, qt, qd);
        FullRows(&c, ft, fd);
        for (i = 0; i < kQRows; i++) {
            DotOrBlank(d, numItems, QDotItem(i), qd[i], qt[i][0]);
            DrawRow(d, numItems, QRowItem(i), qt[i]);
        }
        PaintLight(d, numItems, kItemLight2, FullColor(FullVerdict(&c)));
        for (i = 0; i < kFRows; i++) {
            DotOrBlank(d, numItems, kItemFDot + i, fd[i], ft[i][0]);
            DrawRow(d, numItems, kItemFRow + i, ft[i]);
        }
        MoveTo(100, kSimpleBottom + 3);  LineTo(425, kSimpleBottom + 3);
        MoveTo(100, 296);                LineTo(425, 296);
    }
    SetPort(savePort);
}

/* Which 8-bit byte lanes the failing bits are in: "bits 8-15 + 24-31".
   The Apple card's 32-bit data path is four byte-wide SRAMs, so a lane
   points at one chip. */
static void LaneText(Str255 s, unsigned long diff)
{
    short l, first = 1;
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

static void ShowResults(DialogPtr d, short numItems, CacheStateH h)
{
    Str255 s;
    CacheState c = **h;
    short f = FullVerdict(&c);
    GrafPtr savePort;

    GetPort(&savePort);
    SetPort(d);

    /* ===== Quick Check: is the cache speeding things up? ===== */
    QuickVerdictText(&c, s);
    SetItemText(d, numItems, kItemStatus, s);
    /* the rows themselves are drawn by DrawLights (user items) */

    /* ===== Full Test: are the card's memory chips healthy? ===== */
    switch (f) {
        case kFullRunning:     PSetC(s, "Testing the card's chips\xC9"); break;
        case kFullUnavailable: PSetC(s, "Not for accelerators (Apple cards only)"); break;
        case kFullEmptySlot:   PSetC(s, "No Apple test interface - not run"); break;
        case kFullVM:          PSetC(s, "Virtual Memory is ON - chip test skipped"); break;
        case kFullNoCard:      PSetC(s, "No card RAM found at the test address"); break;
        case kFullNoRAM:       PSetC(s, "No card RAM found at the test address"); break;
        case kFullNoAccess:    PSetC(s, "Card works; it has no chip-test access"); break;
        case kFullFailed:      FailVerdict(s, &c); break;
        case kFullPass:
            PSetC(s, "Card memory chips are healthy");
            PassCount(s, &c);
            break;
        case kFullPassTagUnconfirmed: PSetC(s, "Chips pass; layout isn't Apple's 32K card"); break;
        case kFullNotSafe:
            PSetC(s, c.card == kCardNoVMInfo ? "Can't confirm VM is off - not run"
                   : c.card == kCardNoLock   ? "Couldn't set up the safety lock - not run"
                                             : "Cache not confirmed off - not run");
            break;
        case kFullLeftOff:     PSetC(s, "Flush failed, cache left OFF - restart now"); break;
        default:               PSetC(s, "Waiting\xC9"); break;
    }
    SetItemText(d, numItems, kItemStatus2, s);

    DrawLights(d, numItems, h);
    SetPort(savePort);
}

/* About box: name, version (from our 'vers' 1 resource, so it matches
   Get Info) and the date this code was compiled. It opens short; "More"
   shows the help text below (DITL -4063 has the layout). */
#define kAboutDialog (-4063)
enum {
    kAboutOK = 1, kAboutHelp1 = 7, kAboutHelp2 = 8, kAboutHelp3 = 10, kAboutMore = 11,
    kAboutShortH = 148,         /* window height before "More" */
    kAboutTallH  = 310          /* after: OK moves down by the difference */
};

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
    ShowDialogItem(d, kAboutHelp1);
    ShowDialogItem(d, kAboutHelp2);
    ShowDialogItem(d, kAboutHelp3);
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
    GDHandle gd;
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
    HideDialogItem(d, kAboutHelp1);
    HideDialogItem(d, kAboutHelp2);
    HideDialogItem(d, kAboutHelp3);
#ifdef ABOUT_EXPANDED           /* emulator test builds: open with More pressed */
    AboutExpand(d);
#endif
    /* centred across, and placed so the tall version fits below the menu bar
       (a third of the spare height above it, like an alert) */
    gd = GetMainDevice();
    sr = (**gd).gdRect;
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
#define kRowAlert   (-4062)
#define kRowStrings (-4062)
static const signed char kSimpleTopic[kSRows] = { 0, 1, 2, 3, 4 };
static const signed char kQuickTopic[kQRows]  = { 5, 6, 3, 4, 7, 8 };
static const signed char kFullTopic[kFRows]   = { 9, 10 };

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

static void ShowRowHelp(CacheStateH h, short it)
{
    Str255 txt[kQRows > kSRows ? kQRows : kSRows], head, what, advice, none;
    long dot[kQRows > kSRows ? kQRows : kSRows];
    CacheState c = **h;
    short row = 0, sec = RowOfItem(it, &row), topic, i;
    unsigned char *t;

    if (sec < 0 || (sec > 0 && !c.advanced)) return;
    if (sec == 0)      { SimpleRows(&c, txt, dot); topic = kSimpleTopic[row]; }
    else if (sec == 1) { QuickRows(&c, txt, dot);  topic = kQuickTopic[row]; }
    else               { FullRows(&c, txt, dot);   topic = kFullTopic[row]; }
    t = txt[row];
    if (t[0] == 0) return;

    /* "Label: value" */
    head[0] = 0;
    for (i = 1; i <= t[0] && head[0] < 200; i++) {
        if (t[i] == '\t') { head[++head[0]] = ':'; head[++head[0]] = ' '; }
        else head[++head[0]] = t[i];
    }

    /* Bottom text: what the other answers mean (only when not green), then
       always one colour summary line, so every popup ends the same way. */
    GetIndString(what, kRowStrings, topic * 2 + 1);
    advice[0] = 0;
    if (dot[row] != greenColor) {
        GetIndString(advice, kRowStrings, topic * 2 + 2);
        PCatC(advice, "\r\r");
    }
    if (dot[row] == greenColor)       PCatC(advice, "Green: this check passed.");
    else if (dot[row] == redColor)    PCatC(advice, "Red: a problem was found.");
    else if (dot[row] == yellowColor) PCatC(advice, "Yellow: unclear or partial; see above.");
    else if (dot[row] == blueColor)   PCatC(advice, "Blue: an accelerator, not a cache card.");
    else                              PCatC(advice, "White: not tested, or not needed.");
    none[0] = 0;
    ParamText(head, what, advice, none);
    InitCursor();
    Alert(kRowAlert, 0);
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
    Str255 txt[kQRows > kSRows ? kQRows : kSRows], head, what, sum, none;
    long dot[kQRows > kSRows ? kQRows : kSRows], col;
    CacheState c = **h;
    short n, i, k, listed = 0, type;
    Handle ih;
    Rect r;
    Boolean full = (it == kItemLight2);

    if (c.state == kNotTested || c.cardPending) return;
    if (full && !c.advanced) return;
    if (full) { FullRows(&c, txt, dot); n = kFRows; col = FullColor(FullVerdict(&c)); }
    else      { SimpleRows(&c, txt, dot); n = kSRows; col = QuickColor(&c); }

    PSetC(head, full ? "Full Test: " : "Quick Check: ");
    GetDialogItem(d, numItems + (full ? kItemStatus2 : kItemStatus), &type, &ih, &r);
    if (ih) { Str255 v; GetDialogItemText(ih, v); for (i = 1; i <= v[0] && head[0] < 250; i++) head[++head[0]] = v[i]; }
    GetIndString(what, kRowStrings, full ? 24 : 23);

    sum[0] = 0;
    for (i = 0; i < n; i++) {
        unsigned char *t = txt[i];
        short tab = 0;
        /* list problems only: white rows are "not tested / not needed" */
        if (t[0] == 0 || dot[i] == greenColor || dot[i] == whiteColor) continue;
        for (k = 1; k <= t[0]; k++) if (t[k] == '\t') { tab = k; break; }
        if (!tab) continue;                     /* a message line, not a row */
        PCatC(sum, listed ? ", " : "Not green: ");
        for (k = 1; k < tab && sum[0] < 200; k++) sum[++sum[0]] = t[k];
        PCatC(sum, " (");
        PCatC(sum, ColourName(dot[i]));
        PCatC(sum, ")");
        listed++;
    }
    if (listed)                 PCatC(sum, ". Click a row for details.");
    else if (col == greenColor) PCatC(sum, "All rows passed.");
    else if (col == whiteColor) PCatC(sum, "Nothing failed; the line beside the light says why it wasn't tested.");
    else                        PCatC(sum, "The line beside the light says why.");
    PCatC(sum, "\r\r");
    if (col == greenColor)       PCatC(sum, "Green: passed.");
    else if (col == redColor)    PCatC(sum, "Red: a problem was found.");
    else if (col == yellowColor) PCatC(sum, "Yellow: unclear or partial; see above.");
    else if (col == blueColor)   PCatC(sum, "Blue: an accelerator, not a cache card.");
    else                         PCatC(sum, "White: not tested, or not needed.");
    none[0] = 0;
    ParamText(head, what, sum, none);
    InitCursor();
    Alert(kRowAlert, 0);
}

/* Holding Option in Advanced turns "Run Test" into "Test x128", the
   extended chip test an Option-click starts (the classic Mac way to show
   what Option will do). Changed only when the state flips. */
/* Is Option down right now? Read the keyboard itself: the null events
   the Control Panel hands a cdev don't reliably carry live modifiers. */
static Boolean OptionDown(void)
{
    uint8_t km[16];
    GetKeys(km);
    return (km[0x3A >> 3] & (1 << (0x3A & 7))) != 0;   /* key code $3A */
}

static void UpdateRunTitle(DialogPtr d, short numItems, CacheStateH h, EventRecord *e)
{
    (void)e;
    short want = (*h)->advanced && OptionDown() ? 1 : 0;
    short type; Handle ih; Rect r; Str255 t;
#ifdef FORCE_OPTION                 /* emulator test builds: as if Option were held */
    want = (*h)->advanced;
#endif
    if (want == (*h)->optShown) return;
    (*h)->optShown = want;
    GetDialogItem(d, numItems + kItemTest, &type, &ih, &r);
    PSetC(t, want ? "Test x128" : "Run Test");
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
        RAddC(buf, n, " [");
        RAddC(buf, n, ColourName(dot[i]));
        RAddC(buf, n, "]");
        RLine(buf, n);
    }
}

static void RItem(Ptr buf, long *n, DialogPtr d, short numItems, short item)
{
    short type; Handle ih; Rect r; Str255 v;
    GetDialogItem(d, numItems + item, &type, &ih, &r);
    if (ih) { GetDialogItemText(ih, v); RAddP(buf, n, v); }
}

static void CopyReport(CacheStateH h, DialogPtr d, short numItems)
{
    Str255 txt[kQRows > kSRows ? kQRows : kSRows], s, none;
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
    RAddC(buf, &n, "Quick Check: "); RItem(buf, &n, d, numItems, kItemStatus); RLine(buf, &n);
    SimpleRows(&c, txt, dot); RRows(buf, &n, txt, dot, kSRows);
    RAddC(buf, &n, "Each test:"); RLine(buf, &n);
    QuickRows(&c, txt, dot);  RRows(buf, &n, txt, dot, kQRows);
    if (c.advanced) {
        RAddC(buf, &n, "Full Test: "); RItem(buf, &n, d, numItems, kItemStatus2); RLine(buf, &n);
        FullRows(&c, txt, dot); RRows(buf, &n, txt, dot, kFRows);
    }

    RLine(buf, &n);
    RAddC(buf, &n, "Measurements:"); RLine(buf, &n);
    PSetC(s, "  Clock: "); PCatNum(s, c.mhz10 / 10); PCatC(s, ".");
    PCatNum(s, c.mhz10 % 10); PCatC(s, " MHz");
    RAddP(buf, &n, s); RLine(buf, &n);
    PSetC(s, "  Reads, cache on: "); PCatNum(s, c.onUs); PCatC(s, " us");
    RAddP(buf, &n, s); RLine(buf, &n);
    PSetC(s, "  Reads, cache off: "); PCatNum(s, c.offUs); PCatC(s, " us");
    PCatC(s, " ("); PCatFixed2(s, c.ratio100); PCatC(s, "x)");
    RAddP(buf, &n, s); RLine(buf, &n);
    PSetC(s, "  RBV port B: on "); PCatHex(s, c.rbvOn, 2);
    PCatC(s, ", off "); PCatHex(s, c.rbvOff, 2);
    if (c.rbvBit >= 0) { PCatC(s, ", cache bit "); PCatNum(s, c.rbvBit); }
    else PCatC(s, ", no bit moved");
    RAddP(buf, &n, s); RLine(buf, &n);
    {
        static const char *ans[3] = { "not probed", "answers", "no answer" };
        PSetC(s, "  $52000000 data window: ");  PCatC(s, ans[c.dataSlot]);
        RAddP(buf, &n, s); RLine(buf, &n);
        PSetC(s, "  $52800000 tag window: ");   PCatC(s, ans[c.tagSlot]);
        RAddP(buf, &n, s); RLine(buf, &n);
        PSetC(s, "  $520F0000 DayStar probe: "); PCatC(s, ans[c.slot]);
        RAddP(buf, &n, s); RLine(buf, &n);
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
        if (c.sizeKB < 0) {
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
    PSetC(txt[1], c.advanced ? "" : "Tip: click Advanced first to include each test and the chip test.");
    none[0] = 0;
    ParamText(s, txt[0], txt[1], none);
    InitCursor();
    Alert(kRowAlert, 0);
}

/* ------------------------------------------------------------------ */
/* entry point                                                          */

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
            } else if (RowOfItem(item - numItems, &(short){0}) >= 0) {
                ShowRowHelp(h, item - numItems);         /* a row: explain it */
            } else if (item - numItems == kItemLight || item - numItems == kItemLight2) {
                ShowLightHelp(h, cpDialog, numItems, item - numItems);   /* summary */
            } else if (item - numItems == kItemView) {   /* Advanced / Simple */
                short adv = !(*h)->advanced;
                SetView(cpDialog, numItems, h, adv);
                if (adv) {                       /* Advanced: run everything */
                    (*h)->state = kNotTested;
                    (*h)->card = kCardNotRun;
                    (*h)->cardPending = 1;
                }
                ShowResults(cpDialog, numItems, h);
            } else if (item - numItems == kItemReport) { /* Copy Report */
                CopyReport(h, cpDialog, numItems);
            } else if (item - numItems == kItemTest) {   /* Run Test */
                (*h)->state = kNotTested;
                if ((*h)->advanced) {            /* both tests */
                    /* Option-click: the chip tests 128 times (MacTest Pro's count) */
                    (*h)->extended = ((theEvent && (theEvent->modifiers & optionKey)) || OptionDown()) ? 1 : 0;
                    (*h)->card = kCardNotRun;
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
                RunTest(h);
                ShowResults(cpDialog, numItems, h);
#ifdef ABOUT_ON_OPEN            /* emulator test builds only */
                ShowAbout();
#endif
#ifdef AUTO_CARD_TEST           /* emulator test builds only */
                (*h)->cardPending = 1;
#endif
            } else if ((*h)->cardPending) {
                RunTest(h);
                /* The Apple card doesn't answer DayStar's $520F0000 probe
                   (real IIci, 2026-11-28), so a measured speed-up also lets the
                   chip test try; its first access is itself bus-error guarded. */
                if (!(*h)->accel && (*h)->is030 &&
                    ((*h)->slot != kSlotEmpty || (*h)->ratio100 >= kWorkingRatio) &&
                    (*h)->machType == gestaltMacIIciType)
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

        case updateDev:
        case activDev:
            DrawLights(cpDialog, numItems, h);
            break;

        case closeDev:
            DisposeHandle((Handle)h);
            return 0;
    }
    return cdevValue;
}
