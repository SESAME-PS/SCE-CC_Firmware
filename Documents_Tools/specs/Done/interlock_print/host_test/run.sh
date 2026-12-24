#!/bin/bash
# run.sh : build and run the host test of interlock_text.c (ASan and UBSan). No rig.
cd "$(dirname "$0")" || exit 1
R=../../../../..
gcc -Wall -Wextra -g -fsanitize=address,undefined -Istubs -I$R/CM4/application/header -I$R/Common/header \
    test_interlock_text.c $R/CM4/application/source/interlock_text.c $R/CM4/application/source/printf.c \
    -o "${TMPDIR:-/tmp}/test_interlock_text" && "${TMPDIR:-/tmp}/test_interlock_text"
