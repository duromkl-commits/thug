#!/bin/sh
# Builds cores/swanstation_libretro.dll (Extra Games PS1 core, GPL-3) for
# 32-bit Windows with mingw. thug.exe is 32-bit, so the core must be too
# (no recompiler on x86-32: SwanStation uses its cached interpreter).
#   sh desktop/tools/build_swanstation.sh <work dir>
set -e
W=${1:-/tmp/swanstation-build}
TOOLS=$(cd "$(dirname "$0")" && pwd)
[ -d "$W/src" ] || git clone --depth 1 https://github.com/libretro/swanstation "$W/src"
cd "$W/src"
# MSVC intrinsics -> GCC builtins under mingw
sed -i 's/#ifdef _WIN32/#ifdef _MSC_VER/; s/__builtin_clzl(/__builtin_clzll(/g; s/__builtin_ctzl(/__builtin_ctzll(/g' src/common/bitutils.h
cmake -S . -B "$W/out" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$TOOLS/mingw32.cmake" -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_SHARED_LINKER_FLAGS="-static -static-libgcc -static-libstdc++ -s"
ninja -C "$W/out" swanstation_libretro
echo "$W/out/swanstation_libretro.dll"
