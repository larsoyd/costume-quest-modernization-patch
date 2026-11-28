#!/usr/bin/env bash
set -uo pipefail

refuse() { printf 'refused: %s\n' "$*" >&2; exit 2; }
[ $# -eq 6 ] || refuse "usage: suite.sh GAME_DIR ORIGINAL PATCHED CLOUD_SAVE_DIR OPTIONS_DIR OUT_DIR"
game=$1 original=$2 patched=$3 saves=$4 options=$5 out=$6
here=$(cd "$(dirname "$0")" && pwd)
for f in "$original" "$patched"; do [ -f "$f" ] || refuse "missing binary $f"; done
[ -d "$saves" ] || refuse "missing save dir $saves"
[ -d "$options" ] || refuse "missing options dir $options"
[ -n "${CQ_RUNTIME:-}" ] || refuse "CQ_RUNTIME must name the Steam runtime entry command"
mkdir -p "$out"
gcc -m32 -O2 -fPIC -shared -Wall -o "$out/probe32.so" "$here/probe.c" -ldl || refuse "probe build failed"
export CQ_PROBE_SO=$out/probe32.so CQ_RUNTIME

capture() {
  local name=$1 binary=$2 w=$3 h=$4
  [ -f "$out/$name/probe.log" ] && { echo "[suite] reuse run=$name"; return; }
  rm -rf "${out:?}/$name"
  local start=$SECONDS
  CQ_APPID=115100 CQ_CLOUD_DIR=$saves CQ_INPUT=$here/route_cq1.sh \
    timeout 240 bash "$here/run.sh" "$game" Cq.bin.x86 "$binary" "$out/$name" 170 "$w" "$h" 180 "$options" \
    > "$out/$name.log" 2>&1
  local rc=$?
  echo "[suite] run=$name res=${w}x$h exit=$rc secs=$((SECONDS - start)) $(grep -o 'cloud=[a-z]*' "$out/$name.log")"
  [ "$rc" -eq 0 ] || { echo "[suite] FAIL run=$name harness exit=$rc"; exit 1; }
}

capture ref_2560x1440 "$original" 2560 1440
capture ref_1920x1080 "$original" 1920 1080
capture vanilla_3440x1440 "$original" 3440 1440
capture patched_2560x1440 "$patched" 2560 1440
capture patched_1920x1080 "$patched" 1920 1080
capture patched_3440x1440 "$patched" 3440 1440
capture patched_2560x1080 "$patched" 2560 1080
capture patched_5120x1440 "$patched" 5120 1440

fail=0
check() {
  python3 "$here/check.py" "$@" > "$1.check" && { cat "$1.check"; return; }
  echo "[suite] flaky run=$(basename "$1") first=$(grep 'result=FAIL' "$1.check" | cut -d' ' -f2 | tr '\n' ',')"
  mv "$1" "$1.first"
  local name res
  name=$(basename "$1")
  res=${name#*_}
  capture "$name" "$patched" "${res%x*}" "${res#*x}"
  python3 "$here/check.py" "$@" || fail=1
}
check "$out/patched_2560x1440" 2560 1440 --identical "$out/ref_2560x1440"
check "$out/patched_1920x1080" 1920 1080 --identical "$out/ref_1920x1080"
check "$out/patched_3440x1440" 3440 1440 --reference "$out/ref_2560x1440"
check "$out/patched_2560x1080" 2560 1080 --reference "$out/ref_1920x1080"
check "$out/patched_5120x1440" 5120 1440 --reference "$out/ref_2560x1440"
if python3 "$here/check.py" "$out/vanilla_3440x1440" 3440 1440 --reference "$out/ref_2560x1440" > "$out/vanilla.check"; then
  echo "[suite] FAIL vanilla 21:9 passed, the checks cannot see the defects"
  fail=1
else
  echo "[suite] vanilla 21:9 fails as expected: $(grep -c 'result=FAIL' "$out/vanilla.check") checks"
fi
echo "[suite] result=$([ $fail = 0 ] && echo PASS || echo FAIL)"
exit $fail
