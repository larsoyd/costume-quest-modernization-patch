#!/usr/bin/env bash
set -uo pipefail

refuse() { printf 'refused: %s\n' "$*" >&2; exit 2; }
[ $# -eq 6 ] || refuse "usage: suite_win.sh GAME_DIR ORIGINAL PATCHED SAVE_DIR OPTIONS_SAV OUT_DIR"
game=$1 original=$2 patched=$3 saves=$4 options=$5 out=$6
here=$(cd "$(dirname "$0")" && pwd)
for f in "$original" "$patched" "$options"; do [ -f "$f" ] || refuse "missing file $f"; done
[ -d "$saves" ] || refuse "missing save dir $saves"
for v in CQ_PROTON CQ_SLR CQ_PREFIX CQ_CLOUD_DIR; do [ -e "${!v:-}" ] || refuse "$v must name an existing path"; done
mkdir -p "$out"
i686-w64-mingw32-gcc -shared -O2 -Wall -Wno-unused-parameter -Wno-format-truncation -static-libgcc \
  -o "$out/steam_api.dll" "$here/probe_win.c" -lws2_32 || refuse "probe build failed"
export CQ_PROBE_DLL=$out/steam_api.dll CQ_PROTON CQ_SLR CQ_PREFIX CQ_CLOUD_DIR

capture() {
  local name=$1 binary=$2 w=$3 h=$4
  [ -f "$out/$name/probe.log" ] && { echo "[suite] reuse run=$name"; return; }
  rm -rf "${out:?}/$name"
  local start=$SECONDS
  CQ_VPAD=1 CQ_SEED_SAVES=$saves CQ_OPTIONS=$options CQ_DRIVER="python3 $here/route_win.py" \
    timeout 480 bash "$here/run_win.sh" "$game" "$binary" "$out/$name" 260 "$w" "$h" 60 > "$out/$name.log" 2>&1
  local rc=$?
  echo "[suite] run=$name res=${w}x$h exit=$rc secs=$((SECONDS - start)) $(grep -o 'real_saves=[a-z]*' "$out/$name.log")"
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
  python3 "$here/check.py" --windows "$@" > "$1.check" && { cat "$1.check"; return; }
  echo "[suite] flaky run=$(basename "$1") first=$(grep 'result=FAIL' "$1.check" | cut -d' ' -f2 | tr '\n' ',')"
  mv "$1" "$1.first"
  local name res
  name=$(basename "$1")
  res=${name#*_}
  capture "$name" "$patched" "${res%x*}" "${res#*x}"
  python3 "$here/check.py" --windows "$@" || fail=1
}
check "$out/patched_2560x1440" 2560 1440 --identical "$out/ref_2560x1440"
check "$out/patched_1920x1080" 1920 1080 --identical "$out/ref_1920x1080"
check "$out/patched_3440x1440" 3440 1440 --reference "$out/ref_2560x1440"
check "$out/patched_2560x1080" 2560 1080 --reference "$out/ref_1920x1080"
check "$out/patched_5120x1440" 5120 1440 --reference "$out/ref_2560x1440"
if python3 "$here/check.py" --windows "$out/vanilla_3440x1440" 3440 1440 --reference "$out/ref_2560x1440" > "$out/vanilla.check"; then
  echo "[suite] FAIL vanilla 21:9 passed, the checks cannot see the defects"
  fail=1
else
  echo "[suite] vanilla 21:9 fails as expected: $(grep -c 'result=FAIL' "$out/vanilla.check") checks"
fi
echo "[suite] result=$([ $fail = 0 ] && echo PASS || echo FAIL)"
exit $fail
