#!/bin/bash
# Sets up the rig on a fresh cloud machine from /mnt/project-files/rig-data (no PC access needed).
#   desktop/tools/rig/setup.sh            (ROOT=/tmp/claude-0 by default; SKIP_BUILD=1 to skip the build)
set -e
HERE=$(cd "$(dirname "$0")/../../.." && pwd)
SHARE=${SHARE:-/mnt/project-files/rig-data}
ROOT=${ROOT:-/tmp/claude-0}
mkdir -p "$ROOT/src"
if ! dpkg -s libsdl2-dev:i386 >/dev/null 2>&1; then
  dpkg --add-architecture i386; apt-get update -qq
  apt-get install -y -qq gcc-multilib g++-multilib libsdl2-dev:i386 libgl1:i386 libgl-dev:i386 xvfb imagemagick gdb ninja-build cmake >/dev/null
fi
[ -e /usr/lib/i386-linux-gnu/libSDL2.so ] || ln -s libSDL2-2.0.so /usr/lib/i386-linux-gnu/libSDL2.so
for a in thug-data levels converter-aux thaw-zones; do
  [ -e "$ROOT/src/.$a" ] || { tar xzf "$SHARE/$a.tgz" -C "$ROOT/src"; touch "$ROOT/src/.$a"; }
done
# converter inputs where thaw_level_to_thug.py / th3_import.py expect them
for d in thugscripts th3data fakesounds; do ln -sfn "$ROOT/src/$d" "$ROOT/$d"; done
R=$ROOT/run; mkdir -p "$R/data/levels"
for d in "$ROOT"/src/data/*; do [ "$(basename "$d")" = levels ] || ln -sfn "$d" "$R/data/$(basename "$d")"; done
for l in "$ROOT"/src/out_*/levels/rt_*; do ln -sfn "$l" "$R/data/levels/"; done
[ -f "$R/thug_desktop.ini" ] || printf '[debug]\nfull_log=1\n' > "$R/thug_desktop.ini"
[ "${SKIP_BUILD:-0}" = 1 ] || sh "$HERE/desktop/tools/build_linux32.sh" "$ROOT/bl32" > "$ROOT/bl32.log" 2>&1
echo "rig ready: EXE=$ROOT/bl32/cmake/thug RUN=$R  (THAW zones: $ROOT/src/THAW-Portable--Game, THPS3 data: $R/data/thps3)"
