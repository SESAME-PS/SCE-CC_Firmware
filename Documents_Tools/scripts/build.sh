#!/bin/bash
# build.sh [clean] : build CM7, then CM4, with the Makefile at the top of the repository, and
# print the number of warnings. "clean" deletes all objects first, so the count is complete.
# The products go to CM7/Release_Combined and CM4/Release_Combined.
# The CM4 .hex holds the CM7 image too: flash it with flash_stlink.sh.
cd "$(git -C "$(dirname "$0")" rev-parse --show-toplevel)" || exit 1
L=${TMPDIR:-/tmp}
if [ "$1" = clean ]; then make clean > /dev/null || exit 1; fi
for c in CM7 CM4; do
  make -j8 ${c,,} > $L/build_$c.log 2>&1 || { grep -iE "error[: ]|Error |undefined reference" $L/build_$c.log | head; exit 1; }
  echo "$c built, warnings: $(grep -c 'warning:' $L/build_$c.log) (log $L/build_$c.log)"
done
