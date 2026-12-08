#!/bin/sh
# Host test T3 of the spec task_stats_overflow.
# run.sh old|new : old = the functions without a length (master), new = with a length.
# Writes logs/t3_<mode>.log and logs/t3_<mode>_ref.txt (the full texts, for the R5 diff).
cd "$(dirname "$0")" || exit 1
mkdir -p ../logs
FLAG=""; [ "$1" = "new" ] && FLAG="-DTSO_API_NEW"
gcc -std=gnu11 -Wall -Wextra -Wno-unused-function -Wno-format -I stubs -I ../../../../../CM4/application/header \
    $FLAG -o ${TMPDIR:-/tmp}/tso_t3_$1 test_taskstats.c || exit 1
${TMPDIR:-/tmp}/tso_t3_$1 ../logs/t3_$1_ref.txt | tee ../logs/t3_$1.log
