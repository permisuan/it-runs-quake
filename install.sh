#!/bin/bash
# Add Doom and Quake to a CLONED Micro Player Max card that is mounted on this PC.
# Usage: ./install.sh /path/to/mounted/card
set -euo pipefail
CARD=$(readlink -f "${1:?usage: ./install.sh /path/to/mounted/card}")
cd "$(dirname "$(readlink -f "$0")")"
die() { echo "ABORT: $*" >&2; exit 1; }

F=$CARD/emus/fbneo
[ -f "$F/fbneo" ] && [ -f "$CARD/roms/FBA/pacnpal.zip" ] || die "$CARD does not look like a Micro Player Max card"
[ -f doom/build/doom ] && [ -f quake/build/quake ] && [ -f quake/dl/x/id1/pak0.pak ] || die "run ./build.sh first"
if [ "${ASSUME_CLONE:-}" != yes ]; then
    read -rp "Is this a CLONE, with the original card stored safely? Type CLONE: " a
    [ "$a" = CLONE ] || die "not confirmed"
fi

if [ ! -f "$CARD/quake/id1/pak0.pak" ]; then
    free=$(df --output=avail -k "$CARD" | tail -1)
    [ "$free" -gt 26500 ] || [ -f "$CARD/doom/doom1.wad" ] && [ "$free" -gt 20500 ] || die "not enough free space on the card"
fi

if [ ! -f "$F/real/fbneo" ]; then
    [ "$(head -c 4 "$F/fbneo" | tail -c 3)" = ELF ] || die "emus/fbneo/fbneo is not the stock emulator"
    mkdir -p "$F/real"
    cp "$F/fbneo.ini" "$F/real/"
    mv "$F/fbneo" "$F/real/fbneo"
fi
mkdir -p "$CARD/doom" "$CARD/quake/id1"
cp doom/build/doom doom/build/doom1.wad doom/build/doom1-wad-copyright.txt "$CARD/doom/"
cp quake/build/quake quake/dl/x/slicnse.txt "$CARD/quake/"
cp quake/dl/x/id1/pak0.pak "$CARD/quake/id1/"
[ -f "$CARD/quake/id1/config.cfg" ] || cp quake/config.cfg "$CARD/quake/id1/"
cp launcher.sh "$F/fbneo"
chmod 775 "$F/fbneo" "$F/real/fbneo" "$CARD/doom/doom" "$CARD/quake/quake"

if python3 -c 'import PIL' 2>/dev/null; then
    python3 tools/banner.py "$CARD" DOOM 14 17
    python3 tools/banner.py "$CARD" QUAKE 42 45
else
    echo "Pillow is not installed, so the menu still says Pac & Pal and Dangerous Seed."
fi
sync -f "$CARD"
echo "Done. Unmount the card before removing it."
