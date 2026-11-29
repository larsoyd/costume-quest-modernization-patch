#!/usr/bin/env bash
set -euo pipefail
ROOT=$(cd "$(dirname "$0")" && pwd)
TAG=install
# shellcheck source=lib/common.sh
. "$ROOT/lib/common.sh"

parse_args "$@"
targets=$(find_targets)
[ -n "$targets" ] || refuse "no supported game found, pass --game-dir"

while IFS=$'\t' read -r patch game; do
  exe="$game/$(manifest_value "$patch" EXE)"
  backup="$(dirname "$exe")/$(manifest_value "$patch" BACKUP)"
  original=$(manifest_value "$patch" ORIGINAL_SHA256)
  patched=$(manifest_value "$patch" PATCHED_SHA256)
  log "game=$game exe=$exe"
  current=$(sha_of "$exe")
  if [ "$current" = "$patched" ]; then
    log "already patched sha256=$current"
    continue
  fi
  source=$exe
  if is_earlier "$patch" "$current"; then
    [ -f "$backup" ] || refuse "backup $backup is missing, use Steam to verify the game files"
    source=$backup
  else
    [ "$current" = "$original" ] || refuse "unknown executable sha256=$current, expected $original"
  fi
  if [ -e "$backup" ]; then
    [ "$(sha_of "$backup")" = "$original" ] || refuse "backup $backup exists and is not the original"
  else
    tmp=$(mktemp "$(dirname "$exe")/.cqmod.XXXXXX")
    TMP_FILES+=("$tmp")
    cp -p "$exe" "$tmp"
    mv -n "$tmp" "$backup"
    [ "$(sha_of "$backup")" = "$original" ] || refuse "backup did not verify"
    log "backup=$backup"
  fi
  out=$(mktemp "$(dirname "$exe")/.cqmod.XXXXXX")
  TMP_FILES+=("$out")
  cp "$source" "$out"
  chmod --reference="$exe" "$out"
  grow_to "$out" "$(manifest_optional "$patch" PATCHED_SIZE)"
  apply_changes "$out" "$patch/$(manifest_value "$patch" CHANGES)"
  got=$(sha_of "$out")
  [ "$got" = "$patched" ] || refuse "patched checksum $got does not match $patched"
  mv -f "$out" "$exe"
  if [ "$source" = "$backup" ]; then log "upgraded from sha256=$current to sha256=$got"; else log "patched sha256=$got"; fi
done <<< "$targets"
