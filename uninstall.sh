#!/usr/bin/env bash
set -euo pipefail
ROOT=$(cd "$(dirname "$0")" && pwd)
TAG=uninstall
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
  if [ "$current" = "$original" ]; then
    log "not patched, nothing to restore"
    continue
  fi
  [ "$current" = "$patched" ] || is_earlier "$patch" "$current" || refuse "unknown executable sha256=$current, leaving it alone"
  [ -f "$backup" ] || refuse "backup $backup is missing, use Steam to verify the game files"
  [ "$(sha_of "$backup")" = "$original" ] || refuse "backup $backup does not match the original"
  replace_atomically "$backup" "$exe"
  [ "$(sha_of "$exe")" = "$original" ] || refuse "restore did not verify"
  rm -f "$backup"
  log "restored sha256=$original"
done <<< "$targets"
