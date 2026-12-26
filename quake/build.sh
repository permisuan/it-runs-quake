#!/bin/sh
# Runs inside the namco-doom container: /w is this folder, /d is ../doom.
set -e
rm -rf /w/build; mkdir -p /w/build; cp -r /w/src/quakegeneric/source /w/build/src; cd /w/build/src
cp /w/src/id/snd_dma.c /w/src/id/snd_mix.c /w/src/id/snd_mem.c /w/namco_quake.c /d/namco_audio.c .
# Drop the stubs that namco_quake.c replaces.
sed -i -e '/^void Sys_mkdir/,/^}/d' -e '/^void Sys_Quit/,/^}/d' -e '/^double Sys_FloatTime/,/^}/d' -e '/^void Sys_SendKeyEvents/,/^}/d' sys_null.c
grep -q 'parms.memsize = 8\*1024\*1024' quakegeneric.c
sed -i 's/parms.memsize = 8\*1024\*1024/parms.memsize = 16*1024*1024/' quakegeneric.c
OBJ=$(sed -n '/^OBJS = /,/^$/p' makefile | tr ' \t\\' '\n\n\n' | sed -n 's/\$(OBJEXT)$/.o/p' | sed 's/^snd_null.o$/snd_dma.o snd_mix.o snd_mem.o namco_quake.o/')
CF="-O2 -mips32r2 -mtune=74kc -mhard-float -std=gnu99 -fcommon -fno-strict-aliasing -fwrapv -D_DEFAULT_SOURCE"
printf '%s\n' $OBJ | sed 's/\.o$//' | grep -v namco | xargs -P "$(nproc)" -I{} sh -c "mipsel-linux-gnu-gcc $CF -w -c {}.c -o {}.o"
mipsel-linux-gnu-gcc $CF -Wall -Wno-unused-function -c namco_quake.c -o namco_quake.o
mipsel-linux-gnu-gcc -static -o ../quake $OBJ -lm -lpthread
mipsel-linux-gnu-strip ../quake; file ../quake; ls -l ../quake
