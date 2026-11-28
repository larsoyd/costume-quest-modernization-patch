#!/usr/bin/env bash
set -uo pipefail

w=${CQ_W:?} h=${CQ_H:?} out=${CQ_OUT:?}

shot() {
  echo "$out/$1.ppm" > "$out/dump.req.tmp"
  mv "$out/dump.req.tmp" "$out/dump.req"
  sleep 1
  echo "shot $1 $(date +%s.%N)"
}
press() { xdotool keydown "$1"; sleep 0.15; xdotool keyup "$1"; echo "key $1"; sleep "${2:-1}"; }
hold() { echo "hold $1 $2"; xdotool keydown "$1"; sleep "$2"; xdotool keyup "$1"; sleep 0.5; }
lua() { echo "$1" > "$out/lua.tmp"; mv "$out/lua.tmp" "$out/lua.req"; echo "lua $1"; }

# stage units of the 1280x720 menu to window pixels, centred and fitted to height
point() {
  awk -v w="$w" -v h="$h" -v sx="$1" -v sy="$2" 'BEGIN {
    s = (w * 9 >= h * 16) ? h / 720 : w / 1280
    printf "%d %d", (w - 1280 * s) / 2 + sx * s, (h - 720 * s) / 2 + sy * s }'
}
hover() {
  local x y
  read -r x y <<< "$(point "$1" "$2")"
  xdotool mousemove "$x" "$y"; sleep 0.3
  xdotool mousemove_relative 1 0; sleep 0.3
  xdotool mousemove_relative -- -1 0; sleep 0.8
  echo "hover stage=$1,$2 window=$x,$y"
}

here=$(cd "$(dirname "$0")" && pwd)
timeout 200 python3 -I "$here/pad.py" 190 "$out/pad.req" &
pad=$!
trap 'kill "$pad" 2> /dev/null' EXIT

sleep 14
shot menu
echo "down down" > "$out/pad.tmp"; mv "$out/pad.tmp" "$out/pad.req"
sleep 3
shot pad_down
for sy in 264 322 380 436 494; do hover 640 "$sy"; shot "hy_$sy"; done
for sx in 435 400 845 885; do hover 640 264; hover "$sx" 436; shot "hx_$sx"; done
hover 640 264
press Return 3; press Return 3; press Down 1; press Return 25
for _ in 1 2 3 4 5 6; do press Return 1.5; done
shot hud
hold w 2; hold s 2
shot walk
lua "local p = game.GetLocalPlayer()  game.SpawnAtEntity('Suburbs_ME2', domain.GetDomainFromEntity(p), p)"
sleep 2
hold s 0.7; hold w 0.5; press space 0.5; press space 0.5; hold w 0.3; press space 1
for n in 1 2 3 4 5 6 7 8; do sleep 2.5; shot "battle_$n"; done
