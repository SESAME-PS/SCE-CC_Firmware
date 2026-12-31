#!/bin/bash
# machine_rules_host_test.sh [S6_DIR] : host test of the command rules and the Machine task (machine.c). No board.
# S6_DIR: a copy of the code before S7 (it has CM4/ and Common/); then only the rule part runs, with that code.
HERE=$(cd "$(dirname "$0")" && pwd); ROOT=$(git -C "$HERE" rev-parse --show-toplevel); CODE=${1:-$ROOT}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
gcc -std=gnu11 -Wall -Wextra -g -O1 -fsanitize=address,undefined -fshort-enums ${1:+-DS6_CODE} -I"$HERE/panel_host/stub" -I"$HERE" \
    -I"$CODE/Common/header" -I"$CODE/CM4/application/header" -I"$CODE/CM4/application/source" -I"$ROOT/CM4/Core/Inc" \
    -o "$T/test" "$HERE/machine_rules_host_test.c" || exit 1
"$T/test"
