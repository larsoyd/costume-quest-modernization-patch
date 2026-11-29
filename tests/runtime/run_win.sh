#!/usr/bin/env bash
set -uo pipefail

log() { printf '[run] %s\n' "$*"; }
refuse() { printf 'refused: %s\n' "$*" >&2; exit 2; }

[ $# -ge 7 ] || refuse "usage: run_win.sh GAME_DIR BINARY OUT_DIR SECONDS WIDTH HEIGHT HZ"
game=$1 binary=$2 out=$3 secs=$4 w=$5 h=$6 hz=$7
for v in CQ_PROBE_DLL CQ_PROTON CQ_SLR CQ_PREFIX CQ_CLOUD_DIR; do
  [ -e "${!v:-}" ] || refuse "$v must name an existing path value=${!v:-}"
done
[ -f "$game/Cq.exe" ] || refuse "no Cq.exe in $game"
[ -f "$binary" ] || refuse "binary missing path=$binary"
command -v gamescope > /dev/null || refuse "gamescope not installed"
real_steam=$(realpath "$CQ_CLOUD_DIR/../../../..")
hidden=("$(realpath "$CQ_CLOUD_DIR/../..")" "$(realpath "$CQ_PREFIX")" "$(realpath "$HOME/.steam")")
for d in "${hidden[@]}"; do [ -d "$d" ] || refuse "folder to hide is missing path=$d"; done
tree_sum() { (cd "$1" && find . -type f -print0 | sort -z | xargs -0r sha256sum | sha256sum | cut -c1-16); }
sums_before=$(for d in "${hidden[@]:0:2}"; do tree_sum "$d"; done)

ulimit -c 0
[ "$(ulimit -c)" = 0 ] || refuse "core limit is not 0"
export KDE_DEBUG=1

mkdir -p "$out" "/tmp/cqrun-$UID"
work=$(mktemp -d "/tmp/cqrun-$UID/win.XXXXXX")
root="$work/game"
mkdir -p "$root" "$work/user" "$work/rt" "$work/client" "$work/saves"
chmod 700 "$work/rt"
for e in "$game"/*; do
  case $(basename "$e") in Cq.exe | steam_api.dll) continue ;; esac
  ln -s "$e" "$root/$(basename "$e")"
done
cp "$binary" "$root/Cq.exe"
cp "$CQ_PROBE_DLL" "$root/steam_api.dll"
[ -n "${CQ_SEED_SAVES:-}" ] && cp -p "$CQ_SEED_SAVES"/. "$work/saves" -r
cp -a "$CQ_PREFIX" "$work/compat"
rm -f "$work/compat/pfx.lock"
if [ -n "${CQ_OPTIONS:-}" ]; then
  opt_dir="$work/compat/pfx/drive_c/users/steamuser/AppData/Roaming/Doublefine/CostumeQuest"
  mkdir -p "$opt_dir"
  cp "$CQ_OPTIONS" "$opt_dir/options.sav"
  log "options=$CQ_OPTIONS"
fi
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

start=$(date '+%Y-%m-%d %H:%M:%S')
rm -f "$out/.stopped" "$out/.driver_rc" "$out/probe.log" "$out/rpc.port"
env -i PATH=/usr/bin:/bin HOME="$work/user" USER="$USER" XDG_RUNTIME_DIR="$work/rt" \
  PULSE_SERVER=unix:/nonexistent PIPEWIRE_REMOTE=/nonexistent ALSA_CONFIG_PATH="$work/asound.conf" \
  KDE_DEBUG=1 SteamAppId=115100 SteamGameId=115100 \
  STEAM_COMPAT_DATA_PATH="$work/compat" STEAM_COMPAT_CLIENT_INSTALL_PATH="$work/client" \
  STEAM_COMPAT_INSTALL_PATH="$root" PROTON_LOG=1 PROTON_LOG_DIR="$out" WINEDEBUG="${CQ_WINEDEBUG:--all}" \
  WINEDLLOVERRIDES="steam_api=n;lsteamclient=d;winepulse.drv=d" \
  CQ_PROBE_LOG="Z:${out//\//\\}\\probe.log" CQ_PROBE_SAVES="Z:${work//\//\\}\\saves" \
  CQ_PROBE_PORT_FILE="Z:${out//\//\\}\\rpc.port" CQ_PROBE_VPAD="${CQ_VPAD:-0}" CQ_BARE="${CQ_BARE:-0}" \
  setsid unshare --user --map-root-user --mount bash -c '
    for d in "${@:9}"; do mount -t tmpfs -o size=1m,mode=000 cqhide "$d" || exit 7; done
    mount -t tmpfs -o size=1m,mode=1777 cqx11 /tmp/.X11-unix || exit 7
    ulimit -c 0
    cd "$1"
    exec unshare --user --map-user="$0" --map-group="$0" timeout -k 5 "$(($2 + 60))" gamescope --backend headless -W "$3" -H "$4" -w "$3" -h "$4" -r "$5" -- \
      "$6/_v2-entry-point" --verb=waitforexitandrun -- "$7/proton" waitforexitandrun "$8"' \
  "$(id -u)" "$root" "$secs" "$w" "$h" "$hz" "$CQ_SLR" "$CQ_PROTON" "$root/Cq.exe" "${hidden[@]}" \
  > "$out/stdout.log" 2>&1 &
pid=$!
pgid=$(ps -o pgid= -p "$pid" | tr -d ' ')
log "pid=$pid pgid=$pgid secs=$secs res=${w}x$h hz=$hz steam=$real_steam"
# the game runs in the runtime container, so look below the launched process
stop_game() {
  ps -eo pid=,ppid=,args= | awk -v root="$pid" '
    { parent[$1] = $2; game[$1] = $NF ~ /\\Cq\.exe$/ }
    END { for (p in game) { q = p; while (q in parent && q != root && q > 1) q = parent[q]; if (q == root && game[p]) print p } }' |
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
  log "driver=$CQ_DRIVER sock=tcp:$out/rpc.port"
  (
    CQ_SOCK="tcp:$out/rpc.port" CQ_OUT="$out" CQ_W="$w" CQ_H="$h" CQ_HZ="$hz" \
      timeout "$secs" bash -c "$CQ_DRIVER" > "$out/driver.log" 2>&1
    echo "$?" > "$out/.driver_rc"
    touch "$out/.stopped"
    stop_game
  ) &
  driver_pid=$!
fi

wait "$pid"
rc=$?
kill "$timer_pid" 2>/dev/null || true
[ -n "$driver_pid" ] && wait "$driver_pid" 2>/dev/null
rm -rf "$out/appdata"
cp -r "$work/compat/pfx/drive_c/users/steamuser/AppData/Roaming" "$out/appdata" 2>/dev/null
log "exit=$rc"
crashes=$(coredumpctl list --since "$start" --no-legend 2>/dev/null)
while read -r line; do [ -n "$line" ] && log "crash $line"; done <<< "$crashes"
game_crashes=$(grep -c -i 'cq.exe' <<< "$crashes")
log "crashes=$(grep -c . <<< "$crashes") game_crashes=$game_crashes"
sums_after=$(for d in "${hidden[@]:0:2}"; do tree_sum "$d"; done)
[ "$sums_after" = "$sums_before" ] || { log "FAIL real steam folders changed"; exit 3; }
log "real_folders=unchanged"
grep -c '^\[save\] storage=private' "$out/probe.log" > /dev/null 2>&1 || { log "FAIL probe did not take over save storage"; exit 3; }
[ "$game_crashes" -eq 0 ] || { log "FAIL game crashed"; exit 4; }
[ -f "$out/.stopped" ] || { log "FAIL game exited before the deadline"; exit 5; }
if [ -f "$out/.driver_rc" ]; then
  log "driver_rc=$(cat "$out/.driver_rc")"
  exit "$(cat "$out/.driver_rc")"
fi
exit 0
