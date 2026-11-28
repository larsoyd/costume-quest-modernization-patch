#!/usr/bin/env bash
set -uo pipefail
# runs the patch's machine code at its real addresses against fixed inputs

[ $# -eq 1 ] || { echo "refused: usage run.sh PATCHED_EXE"; exit 2; }
[ -f "$1" ] || { echo "refused: missing $1"; exit 2; }
here=$(cd "$(dirname "$0")" && pwd)
bin=$(mktemp)
trap 'rm -f "$bin"' EXIT
gcc -m32 -O2 -fPIE -pie -Wall -Wextra -o "$bin" "$here/cave_test.c" -lm || exit 2
timeout 30 "$bin" "$1"
