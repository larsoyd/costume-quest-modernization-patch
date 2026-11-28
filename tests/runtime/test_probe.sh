#!/usr/bin/env bash
set -uo pipefail

here=$(cd "$(dirname "$0")" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
pass=0 fail=0
gcc -m32 -O2 -fPIC -shared -Wall -o "$work/probe.so" "$here/probe.c" -ldl || exit 2
gcc -m32 -O2 -fPIC -shared -DFAKE_SDL -o "$work/libfakesdl.so" "$here/probe_host.c" || exit 2
gcc -m32 -O2 -o "$work/host" "$here/probe_host.c" -L"$work" -lfakesdl -Wl,-rpath,"$work" || exit 2

pick() {
  rm -f "$work/log"
  timeout 10 env ${1:+CQ_PROBE_GAME=$1} CQ_PROBE_LOG="$work/log" LD_PRELOAD="$work/probe.so" "$work/host"
  grep -m1 '^\[probe\]' "$work/log"
}

check() {
  local name=$1 want=$2 got
  got=$(pick "${3:-}")
  if [ "$got" = "$want" ]; then pass=$((pass + 1)); echo "[test] $name result=PASS"
  else fail=$((fail + 1)); echo "[test] $name result=FAIL want=\"$want\" got=\"$got\""; fi
}

check default_is_first_game "[probe] game=cq1"
check picks_second_game "[probe] game=cq2" cq2
check picks_first_game "[probe] game=cq1" cq1
check unknown_game_refused "[probe] refused: unknown game=cq3, game hooks off" cq3

if timeout 10 env CQ_PROBE_VPAD=1 CQ_PROBE_LOG="$work/vpad.log" LD_PRELOAD="$work/probe.so" "$work/host"; then
  pass=$((pass + 1)); echo "[test] virtual_gamepad result=PASS"
else
  fail=$((fail + 1)); echo "[test] virtual_gamepad result=FAIL rc=$?"
fi

echo "[test] passed=$pass failed=$fail"
[ "$fail" -eq 0 ]
