#!/usr/bin/env bash
set -uo pipefail

[ $# -eq 1 ] || { echo "refused: usage run.sh PATCHED_EXE"; exit 2; }
[ -f "$1" ] || { echo "refused: missing $1"; exit 2; }
ulimit -c 0
[ "$(ulimit -c)" = 0 ] || { echo "refused: core limit is not 0"; exit 2; }
export KDE_DEBUG=1
here=$(cd "$(dirname "$0")" && pwd)
bin=$(mktemp)
trap 'rm -f "$bin"' EXIT
gcc -m32 -O2 -fPIE -pie -Wall -Wextra -o "$bin" "$here/cave_test.c" -lm || exit 2
timeout 30 "$bin" "$1" || exit 1
[ "$(head -c2 "$1")" = MZ ] || exit 0
timeout 30 "$bin" "$1" 10000000
