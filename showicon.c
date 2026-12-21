/* IIci Cache Check - startup icon.
 *
 * An 'INIT' code resource inside the control panel file. At startup the
 * System runs it once; it only draws the panel's icon in the row of
 * extension icons along the bottom of the screen ("Welcome to Macintosh"),
 * and tests nothing. On a Mac that isn't a IIci or a IIsi (which takes a IIci
 * cache card through an adapter) the icon is crossed out: it has no cache
 * slot. (Which Mac it is comes from the System.)
 *
 * It follows the ShowINIT convention so the icons line up with everyone
 * else's: the next free x-position lives in low memory at $092C, with a
 * checksum at $092E = (position rotated left 1 bit) XOR $1021. A bad
 * checksum means we are the first icon, so start at x = 8.
 *
 * Built as one block of plain 68000 code that runs wherever it is loaded:
 * no global variables and no calls to library routines, so it does not have
 * to patch itself or flush the caches first, as it did up to 1.1.6
 * (build.sh stops if anything in here would need that).
 */
#include <Quickdraw.h>
#include <Memory.h>
#include <Icons.h>
#include <Gestalt.h>      /* for the selector names */

#define kIconID     (-4064)
#define kIconCrossed (-4049)    /* the same, crossed out */
#define kMacIIci    11          /* gestaltMachineType */
#define kMacIIsi    18
#define kSysVersion (*(volatile unsigned short *)0x015A)   /* $0700 = System 7 */
#define kNextH      (*(volatile short *)0x092C)
#define kNextHCheck (*(volatile short *)0x092E)
#define kStep       40
#define kFirstH     8

/* The resource starts here. Every register is kept for the System. */
asm(
"    .text\n"
"    .even\n"
"    .globl SHOWICONSTART\n"
"SHOWICONSTART:\n"
"    movem.l %d0-%d7/%a0-%a6,-(%sp)\n"
"    bsr.w   ShowIconMain\n"
"    movem.l (%sp)+,%d0-%d7/%a0-%a6\n"
"    rts\n"
);

static inline __attribute__((always_inline)) short Check(short h)
{
    unsigned short u = (unsigned short)h;
    return (short)(((u << 1) | (u >> 15)) ^ 0x1021);
}

/* Gestalt called straight through its trap ($A1AD): the C name is a library
   routine here. False if the System doesn't know the selector. */
static inline __attribute__((always_inline)) Boolean Ask(long selector, long *answer)
{
    register long d0 asm("d0") = selector;
    register long a0 asm("a0");
    asm volatile(".short 0xA1AD" : "+d"(d0), "=a"(a0) : : "d1", "d2", "a1", "cc", "memory");
    *answer = a0;
    return (short)d0 == noErr;
}

static __attribute__((used, noinline)) void ShowIconMain(void)
{
    /* Our own QuickDraw world (no app is running yet). A5 must point to a
       longword that holds the address of qd.thePort - not at thePort itself,
       or OpenPort overwrites QuickDraw's pointer to its own globals. */
    struct { QDGlobals qd; long a5slot; } world;
    union { CGrafPort color; GrafPort bw; } port;
    long oldA5, qdVersion = 0, machine = 0;
    Boolean color;
    GDHandle gd = 0;
    Rect dst;
    short h;

    /* The icon calls came with System 7: before that, draw nothing. Up to 1.1.6
       this was not checked, and System 6 stopped with "unimplemented trap" at
       every startup. The colour port and GetMainDevice need Color QuickDraw. */
    if (kSysVersion < 0x0700) return;
    color = Ask(gestaltQuickdrawVersion, &qdVersion) && qdVersion >= gestalt8BitQD;
    if (!Ask(gestaltMachineType, &machine)) machine = 0;
#ifdef kFakeMach                /* emulator test builds: pretend to be another Mac */
    machine = kFakeMach;
#endif

    h = (kNextHCheck == Check(kNextH)) ? kNextH : kFirstH;

    /* A colour port gets the icl8/icl4 picture, a black-and-white port only
       the ICN#. Our file is the current resource file during startup. */
    oldA5 = SetA5((long)&world.a5slot);
    InitGraf(&world.qd.thePort);
    if (color) { OpenCPort(&port.color); gd = GetMainDevice(); }
    else       OpenPort(&port.bw);

    dst = (gd && *gd) ? (**gd).gdRect : world.qd.screenBits.bounds;
    dst.bottom -= 8;
    dst.top     = dst.bottom - 32;
    if (h + 32 > dst.right) h = kFirstH;            /* row full */
    dst.left    = h;
    dst.right   = h + 32;
    PlotIconID(&dst, atNone, ttNone, machine == kMacIIci || machine == kMacIIsi ? kIconID : kIconCrossed);

    if (color) CloseCPort(&port.color);
    else       ClosePort(&port.bw);
    SetA5(oldA5);

    h += kStep;
    kNextH = h;
    kNextHCheck = Check(h);
}
