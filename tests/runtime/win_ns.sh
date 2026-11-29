#!/usr/bin/env bash
set -uo pipefail

# root of a private user, mount and network namespace, then back to the user
if [ "${1:-}" = setup ]; then
  shift
  uid=$1 hide_count=$2
  shift 2
  for d in "${@:1:$hide_count}"; do mount -t tmpfs -o size=1m,mode=000 cqhide "$d" || exit 7; done
  mount -t tmpfs -o size=1m,mode=1777 cqx11 /tmp/.X11-unix || exit 7
  ip link set lo up || exit 7
  ulimit -c 0
  exec unshare --user --map-user="$uid" --map-group="$uid" bash "$0" run "${@:$((hide_count + 1))}"
fi

[ "${1:-}" = run ] || { echo "refused: usage win_ns.sh setup|run"; exit 2; }
root=$2 secs=$3 w=$4 h=$5 hz=$6 slr=$7 proton=$8 out=$9
cd "$root" || exit 2
timeout -k 5 "$((secs + 60))" gamescope --backend headless -W "$w" -H "$h" -w "$w" -h "$h" -r "$hz" -- \
  "$slr/_v2-entry-point" --verb=waitforexitandrun -- "$proton/proton" waitforexitandrun "$root/Cq.exe" &
gs=$!
if [ -n "${CQ_DRIVER:-}" ]; then
  disp=
  for _ in $(seq 150); do
    disp=$(grep -o 'Starting Xwayland on :[0-9]*' "$out/stdout.log" 2>/dev/null | grep -o ':[0-9]*$')
    [ -n "$disp" ] && break
    sleep 0.2
  done
  if [ -z "$disp" ]; then
    echo "refused: gamescope xwayland display not found"
    echo 2 > "$out/.driver_rc"
  else
    echo "[ns] display=$disp"
    DISPLAY=$disp CQ_SOCK="tcp:$out/rpc.port" CQ_OUT="$out" CQ_W="$w" CQ_H="$h" CQ_HZ="$hz" \
      timeout "$secs" bash -c "$CQ_DRIVER" > "$out/driver.log" 2>&1
    echo "$?" > "$out/.driver_rc"
  fi
fi
wait "$gs"
