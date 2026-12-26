#!/bin/sh
# Installed as emus/fbneo/fbneo on a cloned card.
# Pac & Pal starts Doom, Dangerous Seed starts Quake, everything else is stock.
D=/media/mmc
start() {   # folder, program, arguments
    d=$D/$1; p=$2; shift 2
    [ -x $d/$p ] && cd $d || return
    [ -f $p.log ] && mv $p.log $p.log.1
    exec ./$p "$@" > $p.log 2>&1 < /dev/null
}
case "$1" in
*/pacnpal.zip)  start doom doom -iwad $D/doom/doom1.wad ;;
*/dangseed.zip) start quake quake ;;
esac
exec $D/emus/fbneo/real/fbneo "$@"
