#!/usr/bin/env bash
set -uo pipefail

[ $# -eq 1 ] || { echo "refused: usage run_cq2_windows.sh PATCHED_EXE"; exit 2; }
[ -f "$1" ] || { echo "refused: missing $1"; exit 2; }
ulimit -c 0
[ "$(ulimit -c)" = 0 ] || { echo "refused: core limit is not 0"; exit 2; }
export KDE_DEBUG=1
here=$(cd "$(dirname "$0")" && pwd)
bin=$(mktemp)
trap 'rm -f "$bin"' EXIT
gcc -m32 -O2 -fPIE -pie -Wall -Wextra -o "$bin" "$here/cq2_windows_test.c" -lm || exit 2
timeout 30 "$bin" "$1"
