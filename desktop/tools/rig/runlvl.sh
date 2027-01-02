#!/bin/bash
# Headless level test for the THUG port (Linux 32-bit build under Xvfb).
#   runlvl.sh <level folder, e.g. rt_found> [seconds=90] [extra env ...]
# Env: EXE (default /tmp/claude-0/bl32/cmake/thug), RUN (run dir holding data/,
# default /tmp/claude-0/run), OUT (results, default $RUN/out/<level>),
# PS3=1 load as Pro Skater 3 career, TH1=1 as Pro Skater 1 (LOAD=load_SC for THUG levels,
# TH1DATA=thps1_career.txt), TEST=1 run desktop_th3_selftest,
# WALK=1 teleport the skater to every SkaterProximity object, SHOTS="20 40"
# screenshot times in seconds.
# Result: $OUT/thug.log, $OUT/shot_<t>.png, $OUT/bt.txt on a hang or crash,
# and a one-line verdict on stdout: PASS / CRASH / HANG / NOLOAD.
set -u
L=${1:?level folder}; SECS=${2:-90}; shift 2 2>/dev/null || shift $#
EXE=${EXE:-/tmp/claude-0/bl32/cmake/thug}
RUN=${RUN:-/tmp/claude-0/run}
OUT=${OUT:-$RUN/out/$L}
mkdir -p "$OUT"; rm -f "$OUT"/*
DISP=:$(( 90 + RANDOM % 100 ))
Xvfb $DISP -screen 0 1280x720x24 >/dev/null 2>&1 & XV=$!
sleep 1
cd "$RUN"
export THUG_DATA=${THUG_DATA:-$RUN} THUG_DESKTOP_INI=${THUG_DESKTOP_INI:-$RUN/thug_desktop.ini}
export DISPLAY=$DISP SDL_AUDIODRIVER=dummy LIBGL_ALWAYS_SOFTWARE=1
export THUG_AUTOLEVEL=${LOAD:-load_TH4_$L} THUG_AUTODELAY=${DELAY:-40} THUG_AUTOQUIT=$SECS
[ "${PS3:-1}" = 1 ] && export THUG_AUTOPS3=1
[ "${TH1:-0}" = 1 ] && export THUG_AUTOPS1=1	# as the Pro Skater 1 career (LOAD=load_SC for THUG's own levels)
[ "${TEST:-0}" = 1 ] && export THUG_PS3_TEST=1
[ "${WALK:-1}" = 1 ] && export THUG_PS3_WALK=1
for kv in "$@"; do export "$kv"; done
rm -f thug.log
# a fresh Pro Skater 3 career each run: goals won and THPS3 level flags
# (impressed girls, opened areas) from an earlier run stay otherwise
rm -f "$(dirname "$EXE")/thug_ps3_career.dat" "$(dirname "$EXE")/thug_ps3_flags.dat" "$(dirname "$EXE")/thug_ps1_career.dat"
# Pro Skater 1's per-level data (desktop/tools/th1_career.py)
[ -n "${TH1DATA:-}" ] && cp "$TH1DATA" "$(dirname "$EXE")/thps1_career.txt"
if [ "${GDB:-0}" = 1 ]; then gdb -batch -ex run -ex "bt 40" -ex "info sharedlibrary" "$EXE" > "$OUT/stdout.txt" 2>&1 & P=$!; else "$EXE" > "$OUT/stdout.txt" 2>&1 & P=$!; fi
T0=$(date +%s); LIMIT=$(( ${DELAY:-40} + SECS + 240 ))
for t in ${SHOTS:-}; do
  ( sleep $(( ${DELAY:-40} + t )); import -display $DISP -window root "$OUT/shot_$t.png" 2>/dev/null ) &
done
while kill -0 $P 2>/dev/null; do
  sleep 2
  if [ $(( $(date +%s) - T0 )) -gt $LIMIT ]; then
    gdb -p $P -batch -ex "thread apply all bt 25" > "$OUT/bt.txt" 2>&1
    kill -9 $P; V=HANG; break
  fi
done
wait $P 2>/dev/null; RC=$?
kill $XV 2>/dev/null
cp thug.log "$OUT/thug.log" 2>/dev/null
LOG="$OUT/stdout.txt"
if [ -z "${V:-}" ]; then
  if grep -q "autolevel: quitting" "$LOG" 2>/dev/null; then V=PASS
  elif grep -qi "crash\|segfault\|signal" "$LOG" "$OUT/stdout.txt" 2>/dev/null || [ $RC -ne 0 ]; then V="CRASH rc=$RC"
  else V=NOLOAD; fi
fi
grep -q "autolevel: loading" "$LOG" 2>/dev/null || V="$V (level never requested)"
echo "$L $V  log=$LOG"
