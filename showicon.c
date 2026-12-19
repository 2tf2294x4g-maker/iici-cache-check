/* IIci Cache Check - startup icon.
 *
 * An 'INIT' code resource inside the control panel file. At startup the
 * System runs it once; it only draws the panel's icon in the row of
 * extension icons along the bottom of the screen ("Welcome to Macintosh"),
 * and tests nothing.
 *
 * It follows the ShowINIT convention so the icons line up with everyone
 * else's: the next free x-position lives in low memory at $092C, with a
 * checksum at $092E = (position rotated left 1 bit) XOR $1021. A bad
 * checksum means we are the first icon, so start at x = 8.
 */
#include <Quickdraw.h>
#include <Resources.h>
#include <Memory.h>
#include <Icons.h>
#include <Gestalt.h>
#include <Retro68Runtime.h>

#define kIconID     (-4064)
#define kNextH      ((volatile short *)0x092C)
#define kNextHCheck ((volatile short *)0x092E)
#define kStep       40
#define kFirstH     8

static short Check(short h)
{
    unsigned short u = (unsigned short)h;
    return (short)(((u << 1) | (u >> 15)) ^ 0x1021);
}

/* The first instructions, plain 68000 code: the rest needs a 68020 and Color
   QuickDraw's GetMainDevice, so on a 68000 Mac this does nothing (up to 1.2b2 it
   crashed those Macs at every startup). CPUFlag ($012F): 0 = 68000, 1 = 68010. */
asm(
"    .text\n"
"    .even\n"
"    .globl SHOWICONGATE\n"
"SHOWICONGATE:\n"
"    cmpi.b  #2,0x012F.w\n"
"    bcs.s   1f\n"
"    bra.l   SHOWICONMAIN\n"
"1:  rts\n"
);

pascal void ShowIconMain(void)
{
    /* Our own QuickDraw world (no app is running yet). A5 must point to a
       longword that holds the address of qd.thePort - not at thePort itself,
       or OpenPort overwrites QuickDraw's pointer to its own globals. */
    struct { QDGlobals qd; long a5slot; } world;
    GrafPort port;
    CGrafPort cport;
    long oldA5, qdVersion = 0;
    Boolean color;
    short h;

    RETRO68_RELOCATE();

    h = (*kNextHCheck == Check(*kNextH)) ? *kNextH : kFirstH;

    /* Draw with System 7's Icon Utilities (uses the ICN# mask, any screen
       depth). Our file is the current resource file during startup.
       The port decides which icon is drawn: a colour port gets the icl8/icl4
       picture, a black-and-white port only the ICN#. So open a colour port
       whenever Color QuickDraw is there (every IIci). */
    color = Gestalt(gestaltQuickdrawVersion, &qdVersion) == noErr
            && qdVersion >= gestalt8BitQD;
    {
        Rect dst;

        oldA5 = SetA5((long)&world.a5slot);
        InitGraf(&world.qd.thePort);
        if (color)
            OpenCPort(&cport);
        else
            OpenPort(&port);

        {
            Rect scr = world.qd.screenBits.bounds;
            GDHandle gd = GetMainDevice();          /* the real main screen */
            if (gd && *gd) scr = (**gd).gdRect;
            dst.bottom = scr.bottom - 8;
            dst.top    = dst.bottom - 32;
            if (h + 32 > scr.right) h = kFirstH;    /* row full */
        }
        dst.left   = h;
        dst.right  = h + 32;
        PlotIconID(&dst, atNone, ttNone, kIconID);

        if (color)
            CloseCPort(&cport);
        else
            ClosePort(&port);
        SetA5(oldA5);
    }

    h += kStep;
    *kNextH = h;
    *kNextHCheck = Check(h);
}
