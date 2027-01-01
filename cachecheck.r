/* Resources for the IIci Cache Check control panel. */

#include "Multiverse.r"

#define kCreator 'CChk'

/* ---- types the Multiverse headers don't define ---- */
type 'nrct' {
    integer = $$CountOf(RectArray);
    array RectArray { rect; };
};

type 'mach' {
    unsigned hex integer;   /* softMask */
    unsigned hex integer;   /* hardMask */
};

/* ---- the code ---- */
data 'cdev' (-4064, locked) {
    $$read("cachecheck.flt")
};

/* startup icon (see showicon.c): system heap, locked, run once at boot */
data 'INIT' (-4064, sysheap, locked) {
    $$read("showicon.flt")
};

/* softMask $FFFF / hardMask $0000 = appear on every machine */
resource 'mach' (-4064) {
    0xFFFF, 0x0000
};

/* A 68000 Mac: shown instead of the panel (see CACHECDEVGATE in cachecheck.c) */
resource 'ALRT' (-4064) {
    {60, 81, 170, 431},
    -4061,
    {
        OK, visible, sound1,
        OK, visible, sound1,
        OK, visible, sound1,
        OK, visible, sound1
    },
    noAutoCenter
};
resource 'DITL' (-4061) {
    {
        {80, 280, 100, 338}, Button { enabled, "OK" },
        {10, 72, 74, 338}, StaticText { disabled,
            "IIci Cache Check can't run on this Mac. It needs a 68030 processor, "
            "and this Mac has a 68000. Nothing was tested or changed." }
    }
};

/* Control panel area. Left edge 87 is the classic offset; items start past it. */
resource 'nrct' (-4064) {
    {
        {-1, 87, 394, 430}      /* full (Advanced) size; the panel shrinks it to 168 for the simple view */
    }
};

resource 'DITL' (-4064) {
    {
        /* ---- always visible. Rows are 14 apart so Advanced fits 640x480 ---- */
        /*  1 Run ... Test(s)      */ {142, 311, 162, 425}, Button { enabled, "Run Quick Test" },
        /*  2 Advanced / Simple    */ {142, 227, 162, 303}, Button { enabled, "Advanced" },
        /*  3 caption + card name  */ {4, 100, 37, 386}, UserItem { disabled },
        /*  4 big light            */ {40, 100, 64, 124}, UserItem { enabled },
        /*  5 verdict              */ {45, 132, 63, 425}, UserItem { disabled },
        /*  6 this Mac             */ {66, 120, 80, 425}, UserItem { enabled },
        /*  7 CPU                  */ {80, 120, 94, 425}, UserItem { enabled },
        /*  8 cache card           */ {94, 120, 108, 425}, UserItem { enabled },
        /*  9 cache switch         */ {108, 120, 122, 425}, UserItem { enabled },
        /* 10 speed-up             */ {122, 120, 136, 425}, UserItem { enabled },
        /* 11 dot                  */ {68, 104, 78, 114}, UserItem { enabled },
        /* 12 dot                  */ {82, 104, 92, 114}, UserItem { enabled },
        /* 13 dot                  */ {96, 104, 106, 114}, UserItem { enabled },
        /* 14 dot                  */ {110, 104, 120, 114}, UserItem { enabled },
        /* 15 dot                  */ {124, 104, 134, 114}, UserItem { enabled },

        /* ---- advanced (below the simple view's bottom edge) ---- */
        /* 16 heading (drawn)      */ {175, 100, 191, 425}, UserItem { disabled },
        /* 17 row                  */ {194, 120, 208, 425}, UserItem { enabled },
        /* 18 row                  */ {208, 120, 222, 425}, UserItem { enabled },
        /* 19 row                  */ {222, 120, 236, 425}, UserItem { enabled },
        /* 20 row                  */ {236, 120, 250, 425}, UserItem { enabled },
        /* 21 row                  */ {250, 120, 264, 425}, UserItem { enabled },
        /* 22 dot                  */ {196, 104, 206, 114}, UserItem { enabled },
        /* 23 dot                  */ {210, 104, 220, 114}, UserItem { enabled },
        /* 24 dot                  */ {224, 104, 234, 114}, UserItem { enabled },
        /* 25 dot                  */ {238, 104, 248, 114}, UserItem { enabled },
        /* 26 dot                  */ {252, 104, 262, 114}, UserItem { enabled },
        /* 27 heading (drawn)      */ {300, 100, 316, 425}, UserItem { disabled },
        /* 28 (unused)             */ {0, 0, 0, 0}, StaticText { disabled, "" },
        /* 29 Full Test light      */ {317, 100, 341, 124}, UserItem { enabled },
        /* 30 Full Test verdict    */ {322, 132, 340, 425}, UserItem { disabled },
        /* 31 row                  */ {343, 120, 357, 425}, UserItem { enabled },
        /* 32 row                  */ {357, 120, 371, 425}, UserItem { enabled },
        /* 33 dot                  */ {345, 104, 355, 114}, UserItem { enabled },
        /* 34 dot                  */ {359, 104, 369, 114}, UserItem { enabled },
        /* 35 hint                 */ {376, 100, 392, 425}, StaticText { disabled, "Click a result for details. Hold Option for extended testing." },
        /* 36 card picture + menu  */ {4, 393, 36, 425}, UserItem { enabled },
        /* 37 "?" (About box)      */ {144, 100, 160, 116}, UserItem { enabled },
        /* 38 6th Quick Check row  */ {264, 120, 278, 425}, UserItem { enabled },
        /* 39 its dot              */ {266, 104, 276, 114}, UserItem { enabled },
        /* 40 Copy Report          */ {142, 123, 162, 211}, Button { enabled, "Copy Report" },
        /* 41 7th Quick Check row  */ {278, 120, 292, 425}, UserItem { enabled },
        /* 42 its dot              */ {280, 104, 290, 114}, UserItem { enabled },
        /* 43 scroll bar (SetView) */ {0, 0, 0, 0}, UserItem { enabled }
    }
};

/* About box: click the "?" at the bottom left. ^0 = version (from 'vers' 1), ^1 = build date.
   IDs stay in the cdev's own range (-4064..-4033). It opens short (name, version, credits,
   OK + More). "More" hides itself, shows items 8 to 13, moves OK down and grows the window
   (see ShowAbout). Short window: 118 high, OK at 88. Tall: 312 high, OK at 282.
   Text is Geneva 9; the headings and the colour key are drawn by AboutDraw. */
resource 'DLOG' (-4063) {
    {0, 0, 118, 340},
    dBoxProc, invisible, noGoAway, 0x0,
    -4063,
    "",
    noAutoCenter            /* ShowAbout places it so the tall version fits */
};

resource 'DITL' (-4063) {
    {
        /*  1 */ {88, 260, 108, 325}, Button { enabled, "OK" },
        /*  2 */ {14, 16, 46, 48}, Icon { disabled, -4064 },
        /*  3 */ {12, 64, 28, 330}, UserItem { disabled },
        /*  4 */ {31, 64, 43, 330}, StaticText { disabled, "Version ^0, built ^1" },
        /*  5 */ {45, 64, 57, 330}, StaticText { disabled, "Tests Macintosh IIci cache cards." },
        /*  6 */ {59, 64, 71, 330}, StaticText { disabled, "By Greg Campbell. Icons by slomacuser." },
        /*  7 */ {88, 180, 108, 245}, Button { enabled, "More" },
        /*  8 */ {82, 16, 98, 330}, UserItem { disabled },
        /*  9: a static text item holds at most 255 characters */
                 {100, 16, 138, 330}, StaticText { disabled,
            "Click any result or big light for what it means. Press the card picture to name "
            "your card yourself. Copy Report puts every result on the clipboard." },
        /* 10 */ {146, 16, 162, 330}, UserItem { disabled },
        /* 11 */ {164, 16, 202, 330}, StaticText { disabled,
            "In Advanced, hold Option: Run All Tests becomes Test x128 and repeats the chip "
            "tests 128 times, about 3 minutes. Click to stop. Needs Virtual Memory off." },
        /* 12 */ {210, 16, 226, 330}, UserItem { disabled },
        /* 13 */ {228, 16, 274, 330}, UserItem { disabled }
    }
};

/* Help popup (any row, big light or Copy Report). ShowInfo sets the text, places the items
   and sizes the window to fit; the rectangles here are only starting values. */
resource 'DLOG' (-4062) {
    {0, 0, 200, 360},
    dBoxProc, invisible, noGoAway, 0x0,
    -4062,
    "",
    noAutoCenter
};

resource 'DITL' (-4062) {
    {
        /* 1 */ {168, 279, 188, 344}, Button { enabled, "OK" },
        /* 2 heading       */ {14, 16, 30, 344}, UserItem { disabled },
        /* 3 what it means */ {38, 16, 74, 344}, StaticText { disabled, "" },
        /* 4 advice        */ {82, 16, 118, 344}, StaticText { disabled, "" },
        /* 5 colour line   */ {126, 16, 138, 344}, UserItem { disabled },
        /* 6 capacity graph*/ {0, 0, 0, 0}, UserItem { disabled }
    }
};

/* An empty colour table makes the popup a colour window, so the graph can
   use a true light grey. */
data 'dctb' (-4062) {
    $"0000 0000 0000 FFFF"
};


#include "icon.r"
#include "rowhelp.r"

resource 'FREF' (-4064) { 'cdev', 0, "" };

resource 'BNDL' (-4064) {
    kCreator, 0,
    {
        'ICN#', { 0, -4064 },
        'FREF', { 0, -4064 }
    }
};

/* owner (signature) resource */
data kCreator (0) {
    $"0F" "IIci Cache Check"
};

resource 'STR ' (-4064) {
    "IIci Cache Check"
};

resource 'vers' (1) {
    0x01, 0x21, release, 0x00, verUS,
    "1.2.1",
    "1.2.1, tests IIci cache cards"
};
