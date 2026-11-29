#!/usr/bin/env bash
set -uo pipefail

ROOT=$(cd "$(dirname "$0")/.." && pwd)
work=$(mktemp -d)
trap 'chmod -R u+w "$work"; rm -rf "$work"' EXIT
pass=0 fail=0

ok() { pass=$((pass + 1)); echo "[test] $1 result=PASS"; }
bad() { fail=$((fail + 1)); echo "[test] $1 result=FAIL $2"; }
sha() { sha256sum "$1" | cut -d' ' -f1; }

# a fake game exe and a patch that rewrites two words in it
make_patch() {
  local patches=$1 folder=$2 exe=$3
  mkdir -p "$patches/test" "$work/build"
  head -c 4096 /dev/urandom > "$work/build/original"
  printf '\x8b\x44\x53\x8b' | dd of="$work/build/original" bs=1 seek=256 conv=notrunc status=none
  cp "$work/build/original" "$work/build/patched"
  printf '\xe8\x2f\x12\x45' | dd of="$work/build/patched" bs=1 seek=256 conv=notrunc status=none
  printf '\x90\x90\x90\x90' | dd of="$work/build/patched" bs=1 seek=512 conv=notrunc status=none
  local w512
  w512=$(od -An -tx4 -j 512 -N4 "$work/build/original" | tr -d ' \n')
  printf '0x00000100\t0x8b53448b\t0x45122fe8\tviewport\n0x00000200\t0x%s\t0x90909090\tcave\n' "$w512" > "$patches/test/changes.tsv"
  printf 'GAME=test\nRELEASE=yes\nFOLDER=%s\nORIGINAL_SHA256=%s\nPATCHED_SHA256=%s\nEXE=%s\nBACKUP=%s.cqmod-original\nCHANGES=changes.tsv\n' \
    "$folder" "$(sha "$work/build/original")" "$(sha "$work/build/patched")" "$exe" "$(basename "$exe")" > "$patches/test/manifest"
}

fresh() {
  rm -rf "${work:?}/user" "${work:?}/game" "${work:?}/patches"
  make_patch "$work/patches" "Fake Game" "Cq.bin.x86"
  game="$work/user/.local/share/Steam/steamapps/common/Fake Game"
  mkdir -p "$game"
  cp "$work/build/original" "$game/Cq.bin.x86"
  chmod 751 "$game/Cq.bin.x86"
}

run() { HOME="$work/user" timeout 60 bash "$ROOT/$1" --patches-dir "$work/patches" "${@:2}" > "$work/out" 2>&1; }

fresh
if run install.sh && [ "$(sha "$game/Cq.bin.x86")" = "$(sha "$work/build/patched")" ] &&
  [ "$(sha "$game/Cq.bin.x86.cqmod-original")" = "$(sha "$work/build/original")" ] &&
  [ "$(stat -c %a "$game/Cq.bin.x86")" = 751 ]; then ok install_from_steam_library; else bad install_from_steam_library "$(cat "$work/out")"; fi
if run install.sh && grep -q 'already patched' "$work/out"; then ok install_twice_is_noop; else bad install_twice_is_noop "$(cat "$work/out")"; fi
if run uninstall.sh && cmp -s "$game/Cq.bin.x86" "$work/build/original" && [ ! -e "$game/Cq.bin.x86.cqmod-original" ]; then
  ok uninstall_restores_bytes; else bad uninstall_restores_bytes "$(cat "$work/out")"; fi
if run uninstall.sh && grep -q 'nothing to restore' "$work/out"; then ok uninstall_twice_is_noop; else bad uninstall_twice_is_noop "$(cat "$work/out")"; fi

fresh
printf 'x' | dd of="$game/Cq.bin.x86" bs=1 seek=7 conv=notrunc status=none
before=$(sha "$game/Cq.bin.x86")
if ! run install.sh && grep -q 'unknown executable' "$work/out" && [ "$(sha "$game/Cq.bin.x86")" = "$before" ] &&
  [ ! -e "$game/Cq.bin.x86.cqmod-original" ]; then ok unknown_exe_refused; else bad unknown_exe_refused "$(cat "$work/out")"; fi

fresh
sed -i 's/0x8b53448b/0x12345678/' "$work/patches/test/changes.tsv"
if ! run install.sh && grep -q 'holds 0x8b53448b, expected 0x12345678' "$work/out" &&
  cmp -s "$game/Cq.bin.x86" "$work/build/original" && ! compgen -G "$game/.cqmod.*" > /dev/null; then
  ok mismatched_table_refused; else bad mismatched_table_refused "$(cat "$work/out")"; fi

fresh
echo foreign > "$game/Cq.bin.x86.cqmod-original"
if ! run install.sh && grep -q 'is not the original' "$work/out" && cmp -s "$game/Cq.bin.x86" "$work/build/original"; then
  ok foreign_backup_refused; else bad foreign_backup_refused "$(cat "$work/out")"; fi

fresh
cp "$work/build/patched" "$game/Cq.bin.x86"
if ! run uninstall.sh && grep -q 'backup .* is missing' "$work/out" && cmp -s "$game/Cq.bin.x86" "$work/build/patched"; then
  ok uninstall_without_backup_refused; else bad uninstall_without_backup_refused "$(cat "$work/out")"; fi

fresh
run install.sh
echo damaged > "$game/Cq.bin.x86.cqmod-original"
if ! run uninstall.sh && grep -q 'does not match the original' "$work/out" && cmp -s "$game/Cq.bin.x86" "$work/build/patched"; then
  ok damaged_backup_refused; else bad damaged_backup_refused "$(cat "$work/out")"; fi

fresh
chmod 555 "$game"
if ! run install.sh && cmp -s "$game/Cq.bin.x86" "$work/build/original"; then ok read_only_folder_untouched; else bad read_only_folder_untouched "$(cat "$work/out")"; fi
chmod 755 "$game"

fresh
mkdir -p "$work/lib/steamapps/common/Fake Game"
cp "$work/build/original" "$work/lib/steamapps/common/Fake Game/Cq.bin.x86"
printf '"libraryfolders"\n{\n\t"1"\n\t{\n\t\t"path"\t\t"%s"\n\t}\n}\n' "$work/lib" > "$work/user/.local/share/Steam/steamapps/libraryfolders.vdf"
if ! run install.sh && grep -q 'several installs' "$work/out" && cmp -s "$game/Cq.bin.x86" "$work/build/original"; then
  ok duplicate_installs_refused; else bad duplicate_installs_refused "$(cat "$work/out")"; fi
if run install.sh --game-dir "$work/lib/steamapps/common/Fake Game" && cmp -s "$game/Cq.bin.x86" "$work/build/original" &&
  cmp -s "$work/lib/steamapps/common/Fake Game/Cq.bin.x86" "$work/build/patched"; then
  ok game_dir_picks_one; else bad game_dir_picks_one "$(cat "$work/out")"; fi
rm -rf "${work:?}/lib"

fresh
sed -i '/^RELEASE=yes$/d' "$work/patches/test/manifest"
if ! run install.sh && grep -q 'no supported game found' "$work/out" && cmp -s "$game/Cq.bin.x86" "$work/build/original"; then
  ok unreleased_patch_ignored; else bad unreleased_patch_ignored "$(cat "$work/out")"; fi

rm -rf "${work:?}/user/.local/share/Steam/steamapps/common"
if ! run install.sh && grep -q 'no supported game found' "$work/out"; then ok no_game_refused; else bad no_game_refused "$(cat "$work/out")"; fi

# an older release build, rebuilt from the backup
earlier_build() {
  cp "$work/build/patched" "$work/build/earlier"
  printf '\x90\x90\x90\xc3' | dd of="$work/build/earlier" bs=1 seek=1024 conv=notrunc status=none
  printf 'EARLIER_PATCHED_SHA256=0000000000000000000000000000000000000000000000000000000000000000 %s\n' "$(sha "$work/build/earlier")" >> "$work/patches/test/manifest"
  cp "$work/build/earlier" "$game/Cq.bin.x86"
}

fresh
earlier_build
cp "$work/build/original" "$game/Cq.bin.x86.cqmod-original"
if run install.sh && grep -q 'upgraded' "$work/out" && cmp -s "$game/Cq.bin.x86" "$work/build/patched" &&
  cmp -s "$game/Cq.bin.x86.cqmod-original" "$work/build/original" && [ "$(stat -c %a "$game/Cq.bin.x86")" = 751 ]; then
  ok earlier_build_upgraded; else bad earlier_build_upgraded "$(cat "$work/out")"; fi

fresh
earlier_build
cp "$work/build/original" "$game/Cq.bin.x86.cqmod-original"
if run uninstall.sh && cmp -s "$game/Cq.bin.x86" "$work/build/original" && [ ! -e "$game/Cq.bin.x86.cqmod-original" ]; then
  ok earlier_build_restored; else bad earlier_build_restored "$(cat "$work/out")"; fi

fresh
earlier_build
if ! run install.sh && grep -q 'backup .* is missing' "$work/out" && cmp -s "$game/Cq.bin.x86" "$work/build/earlier"; then
  ok earlier_without_backup_refused; else bad earlier_without_backup_refused "$(cat "$work/out")"; fi

fresh
earlier_build
echo damaged > "$game/Cq.bin.x86.cqmod-original"
if ! run install.sh && grep -q 'is not the original' "$work/out" && cmp -s "$game/Cq.bin.x86" "$work/build/earlier"; then
  ok earlier_with_damaged_backup_refused; else bad earlier_with_damaged_backup_refused "$(cat "$work/out")"; fi

# a patch that also appends a section, like the windows build
grow_patch() {
  head -c 512 /dev/zero >> "$work/build/patched"
  printf '\xc3\xc3\xc3\xc3' | dd of="$work/build/patched" bs=1 seek=4096 conv=notrunc status=none
  printf '\x0d\xf0\xad\x0b' | dd of="$work/build/patched" bs=1 seek=4604 conv=notrunc status=none
  printf '0x00001000\t0x00000000\t0xc3c3c3c3\tcqmod\n0x000011fc\t0x00000000\t0x0badf00d\tcqmod\n' >> "$work/patches/test/changes.tsv"
  sed -i "s/^PATCHED_SHA256=.*/PATCHED_SHA256=$(sha "$work/build/patched")\nPATCHED_SIZE=4608/" "$work/patches/test/manifest"
}

fresh
grow_patch
if run install.sh && cmp -s "$game/Cq.bin.x86" "$work/build/patched" && run uninstall.sh && cmp -s "$game/Cq.bin.x86" "$work/build/original"; then
  ok grown_install_and_restore; else bad grown_install_and_restore "$(cat "$work/out")"; fi

fresh
grow_patch
printf '0x00001200\t0x00000000\t0x00000001\tcqmod\n' >> "$work/patches/test/changes.tsv"
if ! run install.sh && grep -q 'offset 0x00001200 cqmod is past the end' "$work/out" && cmp -s "$game/Cq.bin.x86" "$work/build/original"; then
  ok row_past_size_refused; else bad row_past_size_refused "$(cat "$work/out")"; fi

fresh
grow_patch
sed -i 's/^PATCHED_SIZE=.*/PATCHED_SIZE=4000/' "$work/patches/test/manifest"
if ! run install.sh && grep -q 'patched size 4000 is smaller than the original 4096' "$work/out" && cmp -s "$game/Cq.bin.x86" "$work/build/original"; then
  ok size_below_original_refused; else bad size_below_original_refused "$(cat "$work/out")"; fi

echo "[test] passed=$pass failed=$fail"
[ "$fail" -eq 0 ]
