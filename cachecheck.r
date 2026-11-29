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

/* Control panel area. Left edge 87 is the classic offset; items start past it. */
resource 'nrct' (-4064) {
    {
        {-1, 87, 394, 430}      /* full (Advanced) size; the panel shrinks it to 168 for the simple view */
    }
};

resource 'DITL' (-4064) {
    {
        /* ---- always visible ---- */
        /*  1 Run Test           */ {142, 335, 162, 425}, Button { enabled, "Run Test" },
        /*  2 Advanced / Simple  */ {142, 240, 162, 330}, Button { enabled, "Advanced" },
        /*  3 title              */ {4, 100, 20, 360}, StaticText { disabled, "IIci Cache Check" },
        /*  4 big light          */ {24, 100, 48, 124}, UserItem { disabled },
        /*  5 verdict            */ {28, 132, 46, 388}, StaticText { disabled, "Checking..." },
        /*  6 this Mac           */ {54, 120, 70, 425}, UserItem { disabled },
        /*  7 CPU                */ {70, 120, 86, 425}, UserItem { disabled },
        /*  8 cache card         */ {86, 120, 102, 425}, UserItem { disabled },
        /*  9 cache switch       */ {102, 120, 118, 425}, UserItem { disabled },
        /* 10 speed              */ {118, 120, 134, 425}, UserItem { disabled },
        /* 11 dot                */ {57, 104, 67, 114}, UserItem { disabled },
        /* 12 dot                */ {73, 104, 83, 114}, UserItem { disabled },
        /* 13 dot                */ {89, 104, 99, 114}, UserItem { disabled },
        /* 14 dot                */ {105, 104, 115, 114}, UserItem { disabled },
        /* 15 dot                */ {121, 104, 131, 114}, UserItem { disabled },

        /* ---- advanced (below the simple view's bottom edge) ---- */
        /* 16 title              */ {178, 100, 194, 425}, StaticText { disabled, "QUICK CHECK: each test" },
        /* 17 row                */ {196, 120, 212, 425}, UserItem { disabled },
        /* 18 row                */ {212, 120, 228, 425}, UserItem { disabled },
        /* 19 row                */ {228, 120, 244, 425}, UserItem { disabled },
        /* 20 row                */ {244, 120, 260, 425}, UserItem { disabled },
        /* 21 row                */ {260, 120, 276, 425}, UserItem { disabled },
        /* 22 dot                */ {199, 104, 209, 114}, UserItem { disabled },
        /* 23 dot                */ {215, 104, 225, 114}, UserItem { disabled },
        /* 24 dot                */ {231, 104, 241, 114}, UserItem { disabled },
        /* 25 dot                */ {247, 104, 257, 114}, UserItem { disabled },
        /* 26 dot                */ {263, 104, 273, 114}, UserItem { disabled },
        /* 27 title              */ {302, 100, 318, 425}, StaticText { disabled, "FULL TEST: are the card's memory chips OK?" },
        /* 28 (unused; was the Full Test button - Advanced runs both) */ {0, 0, 0, 0}, StaticText { disabled, "" },
        /* 29 Full Test light    */ {324, 100, 348, 124}, UserItem { disabled },
        /* 30 Full Test verdict  */ {328, 132, 346, 425}, StaticText { disabled, "Waiting..." },
        /* 31 row                */ {354, 120, 370, 425}, UserItem { disabled },
        /* 32 row                */ {370, 120, 386, 425}, UserItem { disabled },
        /* 33 dot                */ {357, 104, 367, 114}, UserItem { disabled },
        /* 34 dot                */ {373, 104, 383, 114}, UserItem { disabled },
        /* 35 (unused; was a note line - the window must fit 640x480) */ {0, 0, 0, 0}, StaticText { disabled, "" },
        /* 36 panel icon         */ {6, 393, 38, 425}, UserItem { disabled },
        /* 37 "?" (About box)    */ {12, 370, 28, 386}, UserItem { enabled },
        /* 38 6th Quick Check row */ {276, 120, 292, 425}, UserItem { disabled },
        /* 39 its dot            */ {279, 104, 289, 114}, UserItem { disabled }
    }
};

/* About box: click the "?" left of the icon at the top right. ^0 = version (from 'vers' 1),
   ^1 = build date. IDs stay in the cdev's own range (-4064..-4033). */
resource 'ALRT' (-4063) {
    {0, 0, 120, 320},
    -4063,
    { OK, visible, silent; OK, visible, silent; OK, visible, silent; OK, visible, silent },
    centerMainScreen
};

resource 'DITL' (-4063) {
    {
        /* 1 */ {88, 240, 108, 305}, Button { enabled, "OK" },
        /* 2 */ {14, 16, 46, 48}, Icon { disabled, -4064 },
        /* 3 */ {12, 64, 30, 310}, StaticText { disabled, "IIci Cache Check" },
        /* 4 */ {32, 64, 50, 310}, StaticText { disabled, "Version ^0" },
        /* 5 */ {50, 64, 68, 310}, StaticText { disabled, "Built ^1" },
        /* 6 */ {68, 64, 86, 310}, StaticText { disabled, "Tests the Apple IIci Cache Card." }
    }
};

#include "icon.r"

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
    0x01, 0x10, release, 0x00, verUS,
    "1.1",
    "1.1, tests the Apple IIci Cache Card"
};
