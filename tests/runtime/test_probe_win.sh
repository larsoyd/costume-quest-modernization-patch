#!/usr/bin/env bash
set -uo pipefail

here=$(cd "$(dirname "$0")" && pwd)
wine=${CQ_WINE:-}
[ -x "$wine" ] || { echo "refused: CQ_WINE must name a wine binary value=$wine"; exit 2; }
ulimit -c 0
[ "$(ulimit -c)" = 0 ] || { echo "refused: core limit is not 0"; exit 2; }
export KDE_DEBUG=1
work=$(mktemp -d)
trap 'WINEPREFIX="$work/pfx" timeout 20 "$(dirname "$wine")/wineserver" -k 2>/dev/null; rm -rf "$work"' EXIT
pass=0 fail=0
cc=i686-w64-mingw32-gcc
$cc -shared -O2 -Wall -Wno-unused-parameter -Wno-format-truncation -static-libgcc -o "$work/steam_api.dll" \
  "$here/probe_win.c" -Wl,--out-implib,"$work/libsteam_api.a" -lws2_32 || exit 2
$cc -O2 -Wall -static-libgcc -o "$work/host.exe" "$here/probe_win_host.c" -L"$work" -lsteam_api || exit 2
mkdir -p "$work/saves"

# no display driver and no sound driver, so nothing reaches the desktop
host() {
  rm -f "$work/log"
  env -u DISPLAY -u WAYLAND_DISPLAY WINEPREFIX="$work/pfx" WINEDEBUG=-all \
    WINEDLLOVERRIDES="winex11.drv,winewayland.drv,winepulse.drv,winealsa.drv=d;steam_api=n;mscoree,mshtml=" \
    CQ_BARE=1 CQ_PROBE_LOG="Z:${work//\//\\}\\log" CQ_PROBE_SAVES="${1}" \
    timeout 120 "$wine" "$work/host.exe" "${@:2}" > "$work/out" 2>&1
}

check() {
  local name=$1 want_rc=$2 want=$3 rc
  host "${@:4}"
  rc=$?
  if [ "$rc" = "$want_rc" ] && grep -c -- "$want" "$work/log" "$work/out" > /dev/null 2>&1; then
    pass=$((pass + 1)); echo "[test] $name result=PASS rc=$rc"
  else
    fail=$((fail + 1)); echo "[test] $name result=FAIL rc=$rc want_rc=$want_rc want=\"$want\" $(tr '\n' ' ' < "$work/out" | cut -c1-300)"
  fi
}

saves="Z:${work//\//\\}\\saves"
check private_store_round_trip 0 "wrote=1 got=5 back=hello size=5 count=1 app=115100" "$saves"
if [ -f "$work/saves/CQ_save_9" ]; then pass=$((pass + 1)); echo "[test] save_lands_in_private_folder result=PASS"
else fail=$((fail + 1)); echo "[test] save_lands_in_private_folder result=FAIL"; fi
check redirected_import_refused 3 "refused: SteamRemoteStorage import does not resolve to the probe" "$saves" iat
check unknown_slot_refused 3 "refused: unhandled steam slot iface=utils slot=40" "$saves" slot
check missing_save_folder_refused 3 "refused: CQ_PROBE_SAVES is not a folder" "Z:${work//\//\\}\\nowhere"
echo "[test] passed=$pass failed=$fail"
[ "$fail" -eq 0 ]
