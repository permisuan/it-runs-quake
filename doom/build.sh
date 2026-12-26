#!/bin/sh
# Runs inside the namco-doom container: /w is this folder.
set -e
rm -rf /w/build; mkdir -p /w/build; cp -r /w/src/doomgeneric/doomgeneric /w/build/src; cd /w/build/src
# Saving normally needs a typed name; prefill one for empty slots.
grep -q 'savegamestrings\[choice\]\[0\] = 0;' m_menu.c
sed -i 's/savegamestrings\[choice\]\[0\] = 0;/M_snprintf(savegamestrings[choice], SAVESTRINGSIZE, "SLOT %d", choice + 1);/' m_menu.c
cp /w/doomgeneric_namco.c /w/namco_audio.c .
C=/w/src/chocolate-doom
cp $C/src/i_oplmusic.c $C/src/midifile.c $C/src/midifile.h $C/opl/opl_queue.c $C/opl/opl_queue.h $C/opl/dbopl.c $C/opl/dbopl.h $C/opl/opl.h .
mkdir -p sdl
# The few SDL names these files want, without SDL.
cat > sdl/SDL_endian.h <<'H'
#ifndef NAMCO_SDL_ENDIAN
#define NAMCO_SDL_ENDIAN
#define SDL_LIL_ENDIAN 1234
#define SDL_BIG_ENDIAN 4321
#define SDL_BYTEORDER SDL_LIL_ENDIAN
#define SDL_SwapLE16(x) (x)
#define SDL_SwapLE32(x) (x)
#define SDL_SwapBE16(x) __builtin_bswap16(x)
#define SDL_SwapBE32(x) __builtin_bswap32(x)
typedef enum { opl_v_old, opl_v_new } opl_driver_ver_t;
#endif
H
echo '#include "SDL_endian.h"' > sdl/SDL.h
echo '/* unused */' > sdl/SDL_mixer.h
AUD="i_oplmusic.o midifile.o opl_queue.o dbopl.o mus2mid.o namco_audio.o"
OBJ=$(sed -n 's/^SRC_DOOM = //p' Makefile | sed 's/doomgeneric_xlib.o/doomgeneric_namco.o/')
CF="-O2 -mips32r2 -mhard-float -fno-strict-aliasing -fwrapv -std=gnu11 -DNORMALUNIX -DLINUX -D_DEFAULT_SOURCE -DDOOMGENERIC_RESX=320 -DDOOMGENERIC_RESY=200 -DFEATURE_SOUND -Isdl -include sdl/SDL_endian.h -Dmusic_opl_module=DG_music_module"
printf '%s\n' $OBJ i_oplmusic.o midifile.o opl_queue.o dbopl.o mus2mid.o | sed 's/\.o$//' | xargs -P "$(nproc)" -I{} sh -c "mipsel-linux-gnu-gcc $CF -w -c {}.c -o {}.o"
for f in doomgeneric_namco namco_audio; do mipsel-linux-gnu-gcc $CF -Wall -Wextra -Wno-unused-parameter -c $f.c -o $f.o; done
mipsel-linux-gnu-gcc -static -o ../doom $OBJ $AUD -lm -lpthread
mipsel-linux-gnu-strip ../doom
cp /usr/share/games/doom/doom1.wad ../doom1.wad; cp /usr/share/doc/doom-wad-shareware/copyright ../doom1-wad-copyright.txt
file ../doom; ls -l ..; mipsel-linux-gnu-readelf -hA ../doom | grep -E 'Flags|ISA|FP ABI|ASE|DSP'
