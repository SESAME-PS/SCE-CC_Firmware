#!/bin/bash
# ab_host_test.sh [before [COMMIT]] : host test of ab_record.c with a simulated
# flash and a power cut at each step (no board). "before" tests the ab_record.c
# of COMMIT (default 04c6792) and shows the fault that a layout change had.
set -e
ROOT=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
DEF=
if [ "$1" = before ]; then
  DEF=-DAB_BEFORE
  git -C "$ROOT" show "${2:-04c6792}:CM4/application/source/ab_record.c" > "$T/ab_record.c"
  git -C "$ROOT" show "${2:-04c6792}:CM4/application/header/ab_record.h" > "$T/ab_record.h"
else
  cp "$ROOT/CM4/application/source/ab_record.c" "$ROOT/CM4/application/header/ab_record.h" "$T/"
fi
gcc -Wall -Wextra -g -fsanitize=address,undefined $DEF -I"$T" -I"$ROOT/CM4/Core/Inc" -I"$ROOT/CM4/application/header" \
  -o "$T/test" "$ROOT/Documents_Tools/test_scripts/ab_host_test.c" "$T/ab_record.c"
"$T/test"
