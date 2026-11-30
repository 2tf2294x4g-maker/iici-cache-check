#!/bin/zsh
# Build the IIci Cache Check control panel with Retro68.
# Outputs (in build/):
#   IIci Cache Check.bin  - MacBinary, ready to copy to the Mac
#   IIci Cache Check.dsk  - 1.4 MB HFS floppy image containing it
set -e
cd "${0:A:h}"
TC="$HOME/Retro68-build/toolchain"
BIN="$TC/bin"
mkdir -p build

python3 make_icon.py build/icon.r > /dev/null

"$BIN/m68k-apple-macos-gcc" -O2 -m68030 -Wall -Wno-array-bounds -ffunction-sections \
    -Wl,--mac-flat -Wl,-eCACHECDEVMAIN -Wl,-gc-sections \
    cachecheck.c -o build/cachecheck.flt

# startup icon ('INIT' resource): draws the icon at boot, tests nothing
"$BIN/m68k-apple-macos-gcc" -O2 -m68030 -Wall -Wno-array-bounds -ffunction-sections \
    -Wl,--mac-flat -Wl,-eSHOWICONMAIN -Wl,-gc-sections \
    showicon.c -o build/showicon.flt

cd build
"$BIN/Rez" -I "$TC/RIncludes" -I . -I .. ../cachecheck.r \
    -t cdev -c CChk \
    -o "IIci Cache Check.bin"

# Set the Finder "has bundle" bit so the custom icon shows.
python3 ../set_bundle_bit.py "IIci Cache Check.bin"

# Floppy image for MAME / BlueSCSI / Floppy Emu
rm -f "IIci Cache Check.dsk"
dd if=/dev/zero of="IIci Cache Check.dsk" bs=1024 count=1440 2>/dev/null
"$BIN/hformat" -l "Cache Check" "IIci Cache Check.dsk" > /dev/null
"$BIN/hcopy" -m "IIci Cache Check.bin" ":IIci Cache Check"
"$BIN/humount" > /dev/null
echo "Built: $(pwd)/IIci Cache Check.bin and .dsk"
