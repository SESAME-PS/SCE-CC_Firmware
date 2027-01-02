#!/bin/bash
# task_message_host_test.sh : host test of task_message.c with a simulated FreeRTOS queue (no board).
set -e
ROOT=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
cp "$ROOT/CM4/application/source/task_message.c" "$ROOT/CM4/application/header/task_message.h" "$T/"
# The test file has the simulated kernel, so the firmware headers are empty files.
for h in FreeRTOS queue task crash_record; do : > "$T/$h.h"; done
gcc -std=gnu11 -Wall -Wextra -g -O1 -fsanitize=address,undefined -I"$T" -o "$T/test" "$ROOT/Documents_Tools/test_scripts/task_message_host_test.c"
"$T/test"
