"""Decode the Micron XCeed IIci-128 GALs (U1-U4).

The .jed dumps and the schematic are Bolle's, posted on 68kMLA; they are not included here.
Usage: python3 decode_micron.py DIR   (DIR holds U1.jed .. U4.jed)
Pin names are read from Bolle's schematic; n = active low, N1..N8 = unnamed nets."""
import os, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gal16v8 import decode
D = sys.argv[1] if len(sys.argv) > 1 else '.'
decode(os.path.join(D,'U1.jed'),{1:'CLK_N1',2:'U5_Q4',3:'U5_Q3',4:'U5_Q2',5:'U5_Q1',6:'MATCH',7:'A2',8:'A3',9:'N2',19:'U5_D4',18:'U5_D3',17:'U5_D1',16:'U5_D2',15:'N5',14:'N6',13:'p13',12:'VALID'})
decode(os.path.join(D,'U2.jed'),{1:'A30',2:'MATCH',3:'A0',4:'A1',5:'nSIZ1',6:'nSIZ0',7:'N3',8:'N4',9:'nAS',11:'VALID',19:'nTAG_WE',18:'nU11_WE',17:'nU7_WE',16:'nU6_WE',15:'nU10_WE',14:'N7',13:'DBUF_DIR',12:'nDBUF_OE'})
decode(os.path.join(D,'U3.jed'),{2:'nU3_OE',3:'VALID',4:'nAS',5:'MATCH',6:'nRESET',7:'nSTERM',8:'nCFLUSH',9:'DBUF_DIR',19:'N1',18:'N2',17:'N3',16:'nTAGRESET',15:'nHALT',14:'nBERR',13:'tp13',12:'N8'})
decode(os.path.join(D,'U4.jed'),{2:'U4_PD',3:'N8',4:'nBGACK',5:'nAS',6:'nCENABLE',7:'FC0',8:'nCIOUT',9:'FC1',19:'N4',18:'N7',17:'nSRAM_OE',16:'DBUF_DIR',15:'tp15',14:'CACHE',13:'nSTERM',12:'RnW'})
