#!/usr/bin/env bash

log() { echo "[$TAG] $*"; }
refuse() { echo "[$TAG] refused: $*" >&2; exit 1; }
sha_of() { sha256sum "$1" | cut -d' ' -f1; }

parse_args() {
  GAME_DIR=""
  PATCHES_DIR="${ROOT:?}/patches"
  while [ $# -gt 0 ]; do
    case $1 in
      --game-dir) GAME_DIR=${2:?--game-dir needs a value}; shift 2 ;;
      --patches-dir) PATCHES_DIR=${2:?--patches-dir needs a value}; shift 2 ;;
      -h|--help) echo "usage: $0 [--game-dir DIR]"; exit 0 ;;
      *) refuse "unknown argument $1" ;;
    esac
  done
}

manifest_value() {
  local value
  value=$(grep -E "^$2=" "$1/manifest" | head -1 | cut -d= -f2-)
  [ -n "$value" ] || refuse "manifest in $1 has no $2"
  echo "$value"
}

manifest_optional() { sed -n "s/^$2=//p" "$1/manifest" | head -1; }

# true when the file is a build an earlier release of this patch wrote
is_earlier() {
  local sum
  for sum in $(manifest_optional "$1" EARLIER_PATCHED_SHA256); do
    [ "$sum" = "$2" ] && return 0
  done
  return 1
}

# pads the copy with zeros up to the size of a build that appends a section
grow_to() {
  local file=$1 size=$2 have
  [ -z "$size" ] && return 0
  [[ $size =~ ^[1-9][0-9]*$ ]] || refuse "manifest PATCHED_SIZE $size is not a size"
  have=$(stat -c %s "$file")
  [ "$size" -ge "$have" ] || refuse "patched size $size is smaller than the original $have"
  truncate -s "$size" "$file"
}

steam_libraries() {
  local root vdf
  for root in "$HOME/.local/share/Steam" "$HOME/.steam/steam" "$HOME/.var/app/com.valvesoftware.Steam/.local/share/Steam"; do
    [ -d "$root/steamapps" ] || continue
    echo "$root"
    vdf="$root/steamapps/libraryfolders.vdf"
    [ -f "$vdf" ] && sed -n 's/^[[:space:]]*"path"[[:space:]]*"\(.*\)"[[:space:]]*$/\1/p' "$vdf"
  done
  return 0
}

# prints "patch_dir<TAB>game_dir" for every installed game a patch knows
find_targets() {
  local patch folder exe lib dir found
  for patch in "$PATCHES_DIR"/*/; do
    patch=${patch%/}
    [ -f "$patch/manifest" ] || continue
    grep -qx 'RELEASE=yes' "$patch/manifest" || continue
    folder=$(manifest_value "$patch" FOLDER)
    exe=$(manifest_value "$patch" EXE)
    if [ -n "$GAME_DIR" ]; then
      [ -f "$GAME_DIR/$exe" ] && printf '%s\t%s\n' "$patch" "$(realpath "$GAME_DIR")"
      continue
    fi
    found=$(while IFS= read -r lib; do
      dir="$lib/steamapps/common/$folder"
      [ -f "$dir/$exe" ] && realpath "$dir"
    done < <(steam_libraries) | sort -u)
    [ -z "$found" ] && continue
    [ "$(echo "$found" | wc -l)" -eq 1 ] || refuse "several installs of $folder found ($(echo "$found" | tr '\n' ' ')), pass --game-dir"
    printf '%s\t%s\n' "$patch" "$found"
  done
}

read_word() { od -An -tx4 -j "$(($2))" -N4 "$1" | tr -d ' \n'; }

write_word() {
  local v=$(($3)) bytes
  bytes=$(printf '\\x%02x\\x%02x\\x%02x\\x%02x' $((v & 255)) $((v >> 8 & 255)) $((v >> 16 & 255)) $((v >> 24 & 255)))
  printf '%b' "$bytes" | dd of="$1" bs=1 seek="$(($2))" conv=notrunc status=none
}

# rewrites the copy in place, refusing on the first word that does not match
apply_changes() {
  local file=$1 table=$2 offset old new label have size
  size=$(stat -c %s "$file")
  while IFS=$'\t' read -r offset old new label; do
    [ $((offset + 4)) -le "$size" ] || refuse "offset $offset $label is past the end of the file"
    have=$(read_word "$file" "$offset")
    [ "$((16#$have))" -eq "$((old))" ] || refuse "offset $offset $label holds 0x$have, expected $old"
    write_word "$file" "$offset" "$new"
  done < "$table"
}

replace_atomically() {
  local src=$1 dest=$2 tmp
  tmp=$(mktemp "$(dirname "$dest")/.cqmod.XXXXXX")
  TMP_FILES+=("$tmp")
  cp "$src" "$tmp"
  chmod --reference="$dest" "$tmp"
  mv -f "$tmp" "$dest"
}

TMP_FILES=()
cleanup() { [ "${#TMP_FILES[@]}" -gt 0 ] && rm -f "${TMP_FILES[@]}"; return 0; }
trap cleanup EXIT
