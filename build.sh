#!/bin/bash
# Fetch pinned sources and shareware data, then cross-compile both games with podman or docker.
set -euo pipefail
cd "$(dirname "$(readlink -f "$0")")"
RUN=$(command -v podman || command -v docker) || { echo "podman or docker is required" >&2; exit 1; }

get() {     # repo, commit, folder
    [ -d "$3/.git" ] && return
    git init -q "$3"
    git -C "$3" fetch -q --depth 1 "$1" "$2"
    git -C "$3" checkout -q FETCH_HEAD
}
get https://github.com/ozkl/doomgeneric e257a09527062bfb986b6e5e0780839b6cbd5b71 doom/src/doomgeneric
get https://github.com/chocolate-doom/chocolate-doom 2ddd290b8226e1d1f0c52e344e76150261a8c0c3 doom/src/chocolate-doom
get https://github.com/erysdren/quakegeneric 13052102577c629650cf07a46151a4b6e1b19c3c quake/src/quakegeneric
mkdir -p quake/src/id quake/dl
for f in snd_dma.c snd_mix.c snd_mem.c; do
    [ -s quake/src/id/$f ] || curl -sfL -o quake/src/id/$f \
        https://raw.githubusercontent.com/id-Software/Quake/bf4ac424ce754894ac8f1dae6a3981954bc9852d/WinQuake/$f
done
[ -s quake/dl/quake106.zip ] || curl -fL -o quake/dl/quake106.zip \
    https://ftp.gwdg.de/pub/misc/ftp.idsoftware.com/idstuff/quake/quake106.zip

"$RUN" build -t microplayer-build -f doom/Containerfile doom
"$RUN" run --rm --security-opt label=disable -v "$PWD/doom:/w" microplayer-build sh /w/build.sh
"$RUN" run --rm --security-opt label=disable -v "$PWD/quake:/w" -v "$PWD/doom:/d:ro" microplayer-build sh /w/build.sh
"$RUN" run --rm --security-opt label=disable -v "$PWD/quake:/w" microplayer-build sh -c \
    'mkdir -p /w/dl/x && cd /w/dl/x && unzip -oq ../quake106.zip && lha xqf resource.1'
echo "5906e5998fc3d896ddaf5e6a62e03abb  quake/dl/x/id1/pak0.pak" | md5sum -c
echo "1d7d43be501e67d927e415e0b8f3e29c3bf33075e859721816f652a526cac771  doom/build/doom1.wad" | sha256sum -c
