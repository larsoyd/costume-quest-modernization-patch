#!/usr/bin/env bash
set -uo pipefail

log() { printf '[run] %s\n' "$*"; }
refuse() { printf 'refused: %s\n' "$*" >&2; exit 2; }

[ $# -ge 8 ] || refuse "usage: run.sh GAME_DIR EXE_REL BINARY OUT_DIR SECONDS WIDTH HEIGHT HZ [SAVE_DIR]"
game=$1 exe_rel=$2 binary=$3 out=$4 secs=$5 w=$6 h=$7 hz=$8 saves=${9:-}
probe=${CQ_PROBE_SO:-}
[ -d "$game" ] || refuse "game dir missing path=$game"
[ -f "$binary" ] || refuse "binary missing path=$binary"
[ -f "$probe" ] || refuse "CQ_PROBE_SO not built path=$probe"
command -v gamescope > /dev/null || refuse "gamescope not installed"
cloud=${CQ_CLOUD_DIR:-}
[ -d "$cloud" ] || refuse "CQ_CLOUD_DIR must name the game's cloud save folder path=$cloud"
cloud_sum() { (cd "$cloud" && find . -type f -print0 | sort -z | xargs -0r sha256sum | sha256sum | cut -c1-16); }
cloud_before=$(cloud_sum)

ulimit -c 0
[ "$(ulimit -c)" = 0 ] || refuse "core limit is not 0"
export KDE_DEBUG=1

mkdir -p "$out" "/tmp/cqrun-$UID"
work=$(mktemp -d "/tmp/cqrun-$UID/run.XXXXXX")
root="$work/game"
mkdir -p "$root" "$work/user/.local/share" "$work/rt" "$work/cfg" "$work/cache" "$work/saves"
if [ -n "${CQ_SEED_SAVES:-}" ] && [ -d "$CQ_SEED_SAVES" ]; then
  cp -p "$CQ_SEED_SAVES"/. "$work/saves" -r
else
  cp -p "$cloud"/. "$work/saves" -r
fi
chmod 700 "$work/rt"
for e in "$game"/*; do
  [ "$e" = "$game/$exe_rel" ] && continue
  ln -s "$e" "$root/$(basename "$e")"
done
exe_dir=$(dirname "$exe_rel")
if [ "$exe_dir" != . ]; then
  rm "$root/${exe_rel%%/*}"
  cp -as "$game/${exe_rel%%/*}" "$root/${exe_rel%%/*}"
  rm -f "$root/$exe_rel"
fi
cp "$binary" "$root/$exe_rel"
chmod +x "$root/$exe_rel"
echo "${CQ_APPID:?CQ_APPID required}" > "$root/$exe_dir/steam_appid.txt"
ln -s "$HOME/.steam" "$work/user/.steam"
[ -n "$saves" ] && cp -r "$saves" "$work/user/.local/share/doublefine"
set_res=0
for opt in "$work"/user/.local/share/doublefine/*/options.sav; do
  [ -f "$opt" ] || continue
  set_res=1
  python3 -I - "$opt" "$w" "$h" ${CQ_OPTION_HZ:+"$CQ_OPTION_HZ"} <<'PY' || refuse "cannot set resolution in $opt"
import re, struct, sys
path, w, h = sys.argv[1], sys.argv[2], sys.argv[3]
data = open(path, "rb").read()
head, text = data[:12], data[12:].decode("latin-1")
text = re.sub(r"Xres=\d+", "Xres=" + w, text)
text = re.sub(r"Yres=\d+", "Yres=" + h, text)
if len(sys.argv) > 4:
    text = re.sub(r"Hz=\d+", "Hz=" + sys.argv[4], text)
body = text.encode("latin-1")
open(path, "wb").write(head[:8] + struct.pack("<I", len(body)) + body)
PY
  log "options=$opt res=${w}x$h hz=${CQ_OPTION_HZ:-kept}"
done
[ "$set_res" = 1 ] || refuse "no options.sav under SAVE_DIR to set the resolution in"

cat > "$work/asound.conf" <<'A'
pcm.!default { type null }
ctl.!default { type hw card 0 }
A

pgid=
cleanup() {
  if [ -n "$pgid" ]; then
    ps -o pid,pgid,args -g "$pgid" 2>/dev/null | head -20
    if ps -o args= -g "$pgid" 2>/dev/null | grep -c gamescope > /dev/null; then
      kill -TERM -- "-$pgid" 2>/dev/null
      for _ in 1 2 3 4 5 6 7 8 9 10; do kill -0 -- "-$pgid" 2>/dev/null || break; sleep 0.5; done
      kill -KILL -- "-$pgid" 2>/dev/null
    fi
  fi
  rm -rf "$work"
}
trap cleanup EXIT

mkdir -p "$out/marks"
sock="$out/probe.sock"
rm -f "$sock" "$out/.stopped" "$out/.driver_rc"
start=$(date '+%Y-%m-%d %H:%M:%S')
env -i PATH=/usr/bin:/bin HOME="$work/user" USER="$USER" \
  XDG_RUNTIME_DIR="$work/rt" XDG_CONFIG_HOME="$work/cfg" XDG_CACHE_HOME="$work/cache" \
  XDG_DATA_HOME="$work/user/.local/share" \
  PULSE_SERVER=unix:/nonexistent PIPEWIRE_REMOTE=/nonexistent ALSA_CONFIG_PATH="$work/asound.conf" \
  SDL_AUDIODRIVER=dummy KDE_DEBUG=1 SteamAppId="$CQ_APPID" SteamGameId="$CQ_APPID" \
  CQ_PROBE_LOG="$out/probe.log" CQ_PROBE_PPM="$out/frame.ppm" CQ_PROBE_REQ="$out/dump.req" \
  CQ_PROBE_DUMP_FRAME="${CQ_DUMP_FRAME:--1}" CQ_PROBE_PERIOD="${CQ_PERIOD:-}" \
  CQ_PROBE_LUA="$out/lua.req" CQ_PROBE_SAVES="$work/saves" CQ_PROBE_MARKS="$out/marks" \
  CQ_PROBE_GOTO="${CQ_GOTO:-}" CQ_PROBE_SOCK="$sock" CQ_PROBE_VPAD="${CQ_VPAD:-0}" \
  setsid bash -c 'ulimit -c 0; cd "$1"; exec timeout -k 5 "$(($2 + 30))" gamescope --backend headless -W "$3" -H "$4" -w "$3" -h "$4" -r "$5" -- \
    $9 env LD_PRELOAD="$7" "./$8"' \
  _ "$root" "$secs" "$w" "$h" "$hz" "" "$probe" "$exe_rel" "${CQ_RUNTIME:-}" \
  > "$out/stdout.log" 2>&1 &
pid=$!
pgid=$(ps -o pgid= -p "$pid" | tr -d ' ')
log "pid=$pid pgid=$pgid secs=$secs res=${w}x$h hz=$hz"
game_name=$(basename "$exe_rel" | cut -c1-15)
stop_game() {
  ps -eo pid=,ppid=,comm= | awk -v root="$pid" -v n="$game_name" '
    { parent[$1] = $2; name[$1] = $3 }
    END { for (p in name) { q = p; while (q in parent && q != root && q > 1) q = parent[q]; if (q == root && name[p] == n) print p } }' |
  while read -r p; do
    echo "[run] stop game pid=$p"
    touch "$out/.stopped"
    kill -TERM "$p"
  done
}
(
  sleep "$secs"
  [ -f "$out/.stopped" ] || stop_game
) &
timer_pid=$!

driver_pid=
if [ -n "${CQ_DRIVER:-}" ]; then
  log "driver=$CQ_DRIVER sock=$sock"
  (
    CQ_SOCK="$sock" CQ_OUT="$out" CQ_W="$w" CQ_H="$h" CQ_HZ="$hz" \
      timeout "$secs" bash -c "$CQ_DRIVER" > "$out/driver.log" 2>&1
    drc=$?
    echo "$drc" > "$out/.driver_rc"
    touch "$out/.stopped"
    stop_game
  ) &
  driver_pid=$!
elif [ -n "${CQ_INPUT:-}" ]; then
  disp=
  for _ in $(seq 100); do
    disp=$(grep -o 'Starting Xwayland on :[0-9]*' "$out/stdout.log" 2>/dev/null | grep -o ':[0-9]*$')
    [ -n "$disp" ] && break
    sleep 0.2
  done
  [ -n "$disp" ] || refuse "gamescope xwayland display not found"
  log "display=$disp input=$CQ_INPUT"
  DISPLAY=$disp CQ_OUT=$out CQ_W=$w CQ_H=$h timeout "$secs" bash "$CQ_INPUT" > "$out/input.log" 2>&1 &
fi

wait "$pid"
rc=$?
kill "$timer_pid" 2>/dev/null || true
[ -n "$driver_pid" ] && wait "$driver_pid" 2>/dev/null || true
pgid=
log "exit=$rc"
crashes=$(coredumpctl list --since "$start" --no-legend 2>/dev/null)
while read -r line; do [ -n "$line" ] && log "crash $line"; done <<< "$crashes"
game_crashes=$(grep -c "$game_name" <<< "$crashes")
# headless gamescope segfaults when its client exits, which is noise here
log "crashes=$(grep -c . <<< "$crashes") game_crashes=$game_crashes"
[ "$game_crashes" -eq 0 ] || { log "FAIL game crashed"; exit 4; }
[ -f "$out/.stopped" ] || { log "FAIL game exited before the deadline"; exit 5; }
rc=0
if [ -f "$out/.driver_rc" ]; then
  drc=$(cat "$out/.driver_rc")
  log "driver_rc=$drc"
  [ "$drc" -eq 0 ] || rc=$drc
fi
frames=$(grep -c '^\[frame\]' "$out/probe.log" 2>/dev/null)
log "frames=${frames:-0}"
cloud_after=$(cloud_sum)
if [ "$cloud_after" != "$cloud_before" ]; then
  log "FAIL cloud saves changed before=$cloud_before after=$cloud_after"
  exit 3
fi
grep -c '^\[save\] storage=private' "$out/probe.log" > /dev/null || { log "FAIL probe did not take over save storage"; exit 3; }
log "cloud=unchanged sum=$cloud_after"
exit "$rc"
